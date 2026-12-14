// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAFE_BROWSING_CORE_BROWSER_REALTIME_URL_LOOKUP_SERVICE_BASE_H_
#define COMPONENTS_SAFE_BROWSING_CORE_BROWSER_REALTIME_URL_LOOKUP_SERVICE_BASE_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/common/proto/synced/browser_events.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/referring_app_info/referring_app_info.h"
#include "components/safe_browsing/core/browser/safe_browsing_token_fetcher.h"
#include "components/safe_browsing/core/browser/utils/backoff_operator.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/proto/realtimeapi.pb.h"
#include "components/sessions/core/session_id.h"
#include "net/base/address_list.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/resolve_error_info.h"
#include "url/gurl.h"

namespace net {
struct NetworkTrafficAnnotationTag;
}

namespace network {
struct ResourceRequest;
class SimpleURLLoader;
class SharedURLLoaderFactory;
class SimpleHostResolver;
}  // namespace network

class PrefService;

namespace network::mojom {
class NetworkContext;
}

namespace safe_browsing {

// Suffix for metrics when there is no URL lookup service.
constexpr char kNoRealTimeURLLookupService[] = ".None";

using RTLookupResponseCallback =
    base::OnceCallback<void(bool, bool, std::unique_ptr<RTLookupResponse>)>;

using ReferrerChain =
    google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>;

class VerdictCacheManager;
class ReferrerChainProvider;

// This base class implements the backoff and cache logic for real time URL
// lookup feature.
class RealTimeUrlLookupServiceBase : public KeyedService {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(DnsResolutionResult)
  enum class DnsResolutionResult {
    kSuccess = 0,
    kTimeout = 1,
    kError = 2,
    kSkipped = 3,
    kMaxValue = kSkipped,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/safe_browsing/enums.xml:SafeBrowsingRtDnsResolutionResult)

  // Interface via which a client of this class can surface relevant events in
  // WebUI. All methods must be called on the UI thread.
  class WebUIDelegate {
   public:
    virtual ~WebUIDelegate() = default;

    // Adds the new ping to the set of URT lookup pings. Returns a token that
    // can be used in |AddToURTLookupResponses| to correlate a ping and
    // response.
    virtual int AddToURTLookupPings(const RTLookupRequest& request,
                                    const std::string& oauth_token) = 0;

    // Adds the new response to the set of URT lookup pings.
    virtual void AddToURTLookupResponses(int webui_token,
                                         const RTLookupResponse& response) = 0;
  };

  explicit RealTimeUrlLookupServiceBase(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      VerdictCacheManager* cache_manager,
      base::RepeatingCallback<ChromeUserPopulation()>
          get_user_population_callback,
      ReferrerChainProvider* referrer_chain_provider,
      std::unique_ptr<SafeBrowsingTokenFetcher> token_fetcher,
      PrefService* pref_service,
      WebUIDelegate* webui_delegate,
      IntelligentScanDelegate* intelligent_scan_delegate,
      base::RepeatingCallback<network::mojom::NetworkContext*()>
          network_context_getter);

  RealTimeUrlLookupServiceBase(const RealTimeUrlLookupServiceBase&) = delete;
  RealTimeUrlLookupServiceBase& operator=(const RealTimeUrlLookupServiceBase&) =
      delete;

  ~RealTimeUrlLookupServiceBase() override;

  // Returns the SBThreatType for a combination of
  // RTLookupResponse::ThreatInfo::ThreatType and
  // RTLookupResponse::ThreatInfo::VerdictType
  static SBThreatType GetSBThreatTypeForRTThreatType(
      RTLookupResponse::ThreatInfo::ThreatType rt_threat_type,
      RTLookupResponse::ThreatInfo::VerdictType rt_verdict_type);

  // Returns true if the real time lookups are currently in backoff mode due to
  // too many prior errors. If this happens, the checking falls back to
  // local hash-based method.
  bool IsInBackoffMode() const;

  // Start the full URL lookup for |url| and call |response_callback|
  // on |callback_task_runner| when response is received.
  // This function is overridden in unit tests.
  virtual void StartLookup(
      const GURL& url,
      RTLookupResponseCallback response_callback,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info);

  // Start the full URL lookup for |url| and call |response_callback|
  // on |callback_task_runner| when response is received. |use_cache| may be
  // set to `false` to skip the URL verdict cache check.
  // This function is overridden in unit tests.
  virtual void StartMaybeCachedLookup(
      const GURL& url,
      RTLookupResponseCallback response_callback,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info,
      bool use_cache);

  // Similar to the function StartLookup above,
  // but to send Protego sampled request specifically.
  virtual void SendSampledRequest(
      const GURL& url,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info);

  // Helper function to return a weak pointer.
  base::WeakPtr<RealTimeUrlLookupServiceBase> GetWeakPtr();

  // Returns true if real time URL lookup is enabled. The check is based on
  // pref settings of the associated profile, whether the profile is an off the
  // record profile and the finch flag.
  virtual bool CanPerformFullURLLookup() const = 0;

  // Returns true if this profile has opted-in to include subframe URLs in
  // referrer chain.
  virtual bool CanIncludeSubframeUrlInReferrerChain() const = 0;

  // Returns whether safe browsing database can be checked when real time URL
  // check is enabled.
  virtual bool CanCheckSafeBrowsingDb() const = 0;

  // Returns whether safe browsing high confidence allowlist can be checked when
  // real time URL check is enabled. This should only be used when
  // CanCheckSafeBrowsingDb() returns true.
  virtual bool CanCheckSafeBrowsingHighConfidenceAllowlist() const = 0;

  // Checks if a sample ping can be sent to Safe Browsing.
  virtual bool CanSendRTSampleRequest() const = 0;

  // Returns an email address to be attached to lookup requests, or an empty
  // string if none is available.
  virtual std::string GetUserEmail() const = 0;

  // Returns DM Token for the managed browser.
  virtual std::string GetBrowserDMTokenString() const = 0;

  // Returns DM Token for the managed profile.
  virtual std::string GetProfileDMTokenString() const = 0;

  // Returns the client metadata (browser, profile) information. May be
  // nullptr if ClientMetadata is unavailable.
  virtual std::unique_ptr<enterprise_connectors::ClientMetadata>
  GetClientMetadata() const = 0;

  // Returns the content area email address. This is the email address used for
  // active Gaia filtering.
  virtual std::string GetContentAreaAccountEmail(const GURL& tab_url) const = 0;

  // Returns true if `url` is eligible for a real-time URL lookup.
  virtual bool CanCheckUrl(const GURL& url) = 0;

  // KeyedService:
  // Called before the actual deletion of the object.
  void Shutdown() override;

  // Suffix for logging metrics.
  virtual std::string GetMetricSuffix() const = 0;

  // Returns true if `url` should override the `KnownSafeUrl()` check in
  // `BrowserURLLoaderThrottle`. Used by enterprise to allow checking
  // `chrome://` URLs that may be blocked by an enterprise data protection rule.
  virtual bool ShouldOverrideKnownSafeUrlDecision(const GURL& url) const = 0;

  // Fragments, usernames and passwords are removed, because fragments are only
  // used for local navigations and usernames/passwords are too privacy
  // sensitive.  This method is for internal use only but is made public for
  // testing.
  static GURL SanitizeURL(const GURL& url);

 protected:
  // Called to send the request to the Safe Browsing backend over the network.
  // It also attached an auth header if |access_token_string| is non-empty.
  // A request may not get sent if one is already pending for |url|.
  void MaybeSendRequest(
      const GURL& url,
      const std::string& access_token_string,
      RTLookupResponseCallback response_callback,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      bool is_sampled_report,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info);

  bool shutting_down() const { return shutting_down_; }

 private:
  struct RequestProtoPopulatorState;

  class PendingRTLookupRequestData {
   public:
    PendingRTLookupRequestData();
    PendingRTLookupRequestData(const PendingRTLookupRequestData&) = delete;
    PendingRTLookupRequestData(PendingRTLookupRequestData&&);
    PendingRTLookupRequestData& operator=(const PendingRTLookupRequestData&) =
        delete;
    PendingRTLookupRequestData& operator=(PendingRTLookupRequestData&&);
    ~PendingRTLookupRequestData();

    // Adds the callback to the internal list if it is not null.
    void AddCallback(RTLookupResponseCallback callback);

    void SetLoader(std::unique_ptr<network::SimpleURLLoader> loader);
    void SetRequestPopulatorState(
        std::unique_ptr<RequestProtoPopulatorState> state);

    network::SimpleURLLoader* loader() { return loader_.get(); }
    RequestProtoPopulatorState* request_populator_state() {
      return request_populator_state_.get();
    }
    std::unique_ptr<RequestProtoPopulatorState> take_request_populator_state() {
      return std::move(request_populator_state_);
    }
    bool has_callbacks() { return !callbacks_.empty(); }
    std::vector<RTLookupResponseCallback> take_callbacks() {
      return std::move(callbacks_);
    }

   private:
    std::unique_ptr<network::SimpleURLLoader> loader_;
    std::vector<RTLookupResponseCallback> callbacks_;
    std::unique_ptr<RequestProtoPopulatorState> request_populator_state_;
  };

  // The URL used as a key to this map is expected to have been sanitized
  // by a call to SanitizeURL().
  using PendingRTLookupRequests =
      base::flat_map<GURL, PendingRTLookupRequestData>;

  // Removes URLs and IP addresses that were recorded before
  // |min_allowed_timestamp|. If |should_remove_subresource_url| is true, also
  // removes subresource URLs. If `should_remove_ip_addresses` is true, clears
  // `ip_addresses` on all entries.
  static void SanitizeReferrerChainEntries(
      ReferrerChain* referrer_chain,
      std::optional<base::Time> min_allowed_timestamp,
      bool should_remove_subresource_url,
      bool should_remove_ip_addresses);

  // Stores state for populating the request proto asynchronously.
  struct RequestProtoPopulatorState {
    RequestProtoPopulatorState(
        std::unique_ptr<RTLookupRequest> request,
        base::OnceCallback<void(std::unique_ptr<RTLookupRequest>)> callback);
    ~RequestProtoPopulatorState();

    // The request being populated.
    std::unique_ptr<RTLookupRequest> request;
    // The callback to run when the request is fully populated.
    base::OnceCallback<void(std::unique_ptr<RTLookupRequest>)> callback;
    // The host resolver used for DNS resolution.
    std::unique_ptr<network::SimpleHostResolver> simple_host_resolver;
    // The time when DNS resolution started.
    base::TimeTicks dns_start_time;
    // Timer to abort DNS resolution if it takes too long.
    base::OneShotTimer dns_timer;
  };

  // Returns the endpoint that the URL lookup will be sent to.
  virtual GURL GetRealTimeLookupUrl() const = 0;

  // Returns the traffic annotation tag that is attached in the simple URL
  // loader.
  virtual net::NetworkTrafficAnnotationTag GetTrafficAnnotationTag() const = 0;

  // Returns true if real time URL lookup with GAIA token is enabled.
  virtual bool CanPerformFullURLLookupWithToken() const = 0;

  // Returns the user gesture limit of the referrer chain.
  virtual int GetReferrerUserGestureLimit() const = 0;

  // Returns true if page load tokens can be attached to requests.
  virtual bool CanSendPageLoadToken() const = 0;

  // Returns true if server IP addresses can be included in referrer chain
  // entries (including via DNS resolution).
  virtual bool CanIncludeIpAddressesInReferrerChain() const = 0;

  // Gets access token, called if |CanPerformFullURLLookupWithToken| returns
  // true.
  void GetAccessToken(
      const GURL& url,
      RTLookupResponseCallback response_callback,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info);

  // Called when the access token is obtained from |token_fetcher_|.
  void OnGetAccessToken(
      const GURL& url,
      RTLookupResponseCallback response_callback,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      base::TimeTicks get_token_start_time,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info,
      const std::string& access_token);

  // Gets a dm token string to be set in a request proto.
  virtual std::optional<std::string> GetDMTokenString() const = 0;

  // Returns whether real time URL requests should include credentials.
  virtual bool ShouldIncludeCredentials() const = 0;

  // Gets the minimum timestamp allowed for referrer chains. Returns nullopt if
  // there is no such restriction.
  virtual std::optional<base::Time> GetMinAllowedTimestampForReferrerChains()
      const = 0;

  // Returns the Llama forced trigger capability that helps the server set Llama
  // forced trigger info in the response.
  RTLookupRequest::LlamaForcedTriggerCapability
  MaybeGetLlamaForcedTriggerCapability() const;

  // Called to get cache from |cache_manager|. Returns the cached response if
  // there's a cache hit; nullptr otherwise.
  std::unique_ptr<RTLookupResponse> GetCachedRealTimeUrlVerdict(
      const GURL& url);

  // Stores `response` in `cache_manager_` if available and non-empty.
  void MayBeCacheRealTimeUrlVerdict(const RTLookupResponse& response);

  // Maybe logs protego ping times to preferences. The base class provides this
  // as an empty implementation that subclasses can implement. This method gets
  // called as a part of `SendRequest()`. If |sent_with_token| is true, updates
  // the last ping time of the with-token ping time. Otherwise, updates the last
  // ping time of the without-token ping time.
  virtual void MaybeLogLastProtegoPingTimeToPrefs(bool sent_with_token) {}

  // Fills in the ReferringAppInfo field pertaining to a referring WebAPK, if
  // appropriate. The safe_browsing::ReferringAppInfo message should already
  // have been added to the RTLookupRequest.
  virtual void MaybeFillReferringWebApk(
      const internal::ReferringAppInfo& referring_app_info,
      RTLookupRequest& request) {}

  // Returns the initiator (e.g. Chrome extension or CDP automation actor)
  // driving the navigation in the tab identified by `tab_id`, if Chrome can
  // determine one synchronously. The base implementation returns
  // `std::nullopt`; the enterprise service overrides it so the server can
  // attribute the reporting events it generates for the request. Called on the
  // UI thread.
  virtual std::optional<chrome::cros::reporting::proto::EventInitiatorInfo>
  GetEventInitiator(SessionID tab_id) const;

  // Get a resource request with URL, load_flags and method set.
  std::unique_ptr<network::ResourceRequest> GetResourceRequest();

  void SendRequestInternal(
      const GURL& url,
      std::unique_ptr<network::ResourceRequest> resource_request,
      const std::string& req_data,
      std::optional<std::string> access_token_string,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      ChromeUserPopulation::UserPopulation user_population,
      bool is_sampled_report,
      std::optional<int> webui_token);

  // Called when the response from the real-time lookup remote endpoint is
  // received. |url| is the URL that was looked up and can be used as a key into
  // the |pending_requests_| map. |access_token_string| is used for calling
  // |SafeBrowsingTokenFetcher::OnInvalidAccessToken| in case the response code
  // is HTTP_UNAUTHORIZED. |request_start_time| is the time when the request was
  // sent. |response_body| is the response received.
  void OnURLLoaderComplete(
      const GURL& url,
      std::optional<std::string> access_token_string,
      ChromeUserPopulation::UserPopulation user_population,
      base::TimeTicks request_start_time,
      bool is_sampled_report,
      scoped_refptr<base::SequencedTaskRunner> response_callback_task_runner,
      std::optional<int> webui_token,
      std::optional<std::string> response_body);

  // Fills in fields in |RTLookupRequest|.  |url| is expected to be already
  // sanitized.
  void StartFillingRequestProto(
      const GURL& url,
      bool is_sampled_report,
      SessionID tab_id,
      std::optional<internal::ReferringAppInfo> referring_app_info,
      base::OnceCallback<void(std::unique_ptr<RTLookupRequest>)> callback);

  // Called when the IP addresses are fetched and adds them to the request.
  void OnLocalIpsFetched(const GURL& url,
                         base::RepeatingClosure barrier_closure,
                         std::vector<std::string> ip_addresses);

  // Callback when DNS resolution completes. Adds the resolved IP to the
  // request.
  void OnDnsResolved(
      const GURL& url,
      base::RepeatingClosure barrier_closure,
      int result,
      const net::ResolveErrorInfo& resolve_error_info,
      const net::AddressList& resolved_addresses,
      const net::HostResolverEndpointResults& alternative_endpoints);

  // Callback when DNS resolution times out.
  void OnDnsTimeout(const GURL& url, base::RepeatingClosure barrier_closure);

  // Helper method called when DNS resolution completes or times out.
  void DnsResolutionComplete(const GURL& url,
                             base::RepeatingClosure barrier_closure,
                             DnsResolutionResult resolution_result,
                             std::optional<std::string> dns_ip);

  // Called when all fields in the request proto are populated.
  void OnAllRequestProtoFieldsPopulated(const GURL& url);

  // Called when the request proto is filled and ready to be sent.
  void OnRequestProtoFilled(
      const GURL& sanitized_url,
      const std::string& access_token_string,
      scoped_refptr<base::SequencedTaskRunner> callback_task_runner,
      bool is_sampled_report,
      std::unique_ptr<RTLookupRequest> request);

  // Logs |request| and |oauth_token| on any open
  // chrome://safe-browsing pages. Returns a token that can be passed
  // to `LogLookupResponseForToken` to associate a request and
  // response.
  std::optional<int> LogLookupRequest(const RTLookupRequest& request,
                                      const std::string& oauth_token);

  // Logs |response| on any open chrome://safe-browsing pages.
  void LogLookupResponseForToken(std::optional<int> token,
                                 const RTLookupResponse& response);

  SEQUENCE_CHECKER(sequence_checker_);

  // The token fetcher used for getting access token.
  std::unique_ptr<SafeBrowsingTokenFetcher> token_fetcher_;

  // The URLLoaderFactory we use to issue network requests.
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;

  // Unowned object used for getting and storing real time url check cache.
  raw_ptr<VerdictCacheManager, DanglingUntriaged> cache_manager_;

  // All requests that are sent but haven't received a response yet.
  PendingRTLookupRequests pending_requests_;

  // Unowned object used for getting preference settings.
  raw_ptr<PrefService> pref_service_;

  // Used to populate the ChromeUserPopulation field in requests.
  base::RepeatingCallback<ChromeUserPopulation()> get_user_population_callback_;

  // Unowned object used to retrieve referrer chains.
  raw_ptr<ReferrerChainProvider, DanglingUntriaged> referrer_chain_provider_;

  // Helper object that manages backoff state.
  std::unique_ptr<BackoffOperator> backoff_operator_;

  // May be null on certain platforms that don't support chrome://safe-browsing
  // and in unit tests. If non-null, guaranteed to outlive this object by
  // contract.
  raw_ptr<WebUIDelegate> webui_delegate_ = nullptr;

  // Unowned object used for getting the supported intelligent scan model type.
  raw_ptr<IntelligentScanDelegate> intelligent_scan_delegate_;

  // Provides the NetworkContext to be used for DNS resolution. Can be a null
  // callback for testing.
  base::RepeatingCallback<network::mojom::NetworkContext*()>
      network_context_getter_;

  // True if Shutdown() has already been called, or started running. This allows
  // us to skip unnecessary calls to SendRequest().
  bool shutting_down_ = false;

  friend class RealTimeUrlLookupServiceTest;
  friend class ChromeEnterpriseRealTimeUrlLookupServiceTest;

  base::WeakPtrFactory<RealTimeUrlLookupServiceBase> weak_factory_{this};

};  // class RealTimeUrlLookupServiceBase

}  // namespace safe_browsing

#endif  // COMPONENTS_SAFE_BROWSING_CORE_BROWSER_REALTIME_URL_LOOKUP_SERVICE_BASE_H_
