// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/realtime/url_lookup_service.h"

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "build/build_config.h"
#include "components/content_settings/core/browser/content_settings_mock_observer.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/safe_browsing/buildflags.h"
#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"
#include "components/safe_browsing/core/browser/referrer_chain_provider.h"
#include "components/safe_browsing/core/browser/referring_app_info/referring_app_info.h"
#include "components/safe_browsing/core/browser/safe_browsing_token_fetcher.h"
#include "components/safe_browsing/core/browser/test_safe_browsing_token_fetcher.h"
#include "components/safe_browsing/core/browser/verdict_cache_manager.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/unified_consent/pref_names.h"
#include "components/unified_consent/unified_consent_service.h"
#include "components/variations/service/variations_service.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_network_context.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/platform_test.h"
#include "url/scheme_host_port.h"

using ::testing::_;
using testing::DoAll;
using testing::Return;
using testing::SetArgPointee;

namespace safe_browsing {

namespace {
constexpr char kRealTimeLookupUrlPrefix[] =
    "https://safebrowsing.google.com/safebrowsing/clientreport/realtime";

constexpr char kTestUrl[] = "http://example.test/";
constexpr char kTestReferrerUrl[] = "http://example.referrer/";
constexpr char kTestSubframeUrl[] = "http://iframe.example.test/";
constexpr char kTestSubframeReferrerUrl[] = "http://iframe.example.referrer/";

class MockReferrerChainProvider : public ReferrerChainProvider {
 public:
  virtual ~MockReferrerChainProvider() = default;
  MOCK_METHOD3(IdentifyReferrerChainByRenderFrameHost,
               AttributionResult(content::RenderFrameHost* rfh,
                                 int user_gesture_count_limit,
                                 ReferrerChain* out_referrer_chain));
  MOCK_METHOD5(IdentifyReferrerChainByEventURL,
               AttributionResult(const GURL& event_url,
                                 SessionID event_tab_id,
                                 const content::GlobalRenderFrameHostId&
                                     event_outermost_main_frame_id,
                                 int user_gesture_count_limit,
                                 ReferrerChain* out_referrer_chain));
  MOCK_METHOD4(IdentifyReferrerChainByEventURL,
               AttributionResult(const GURL& event_url,
                                 SessionID event_tab_id,
                                 int user_gesture_count_limit,
                                 ReferrerChain* out_referrer_chain));
  MOCK_METHOD3(IdentifyReferrerChainByPendingEventURL,
               AttributionResult(const GURL& event_url,
                                 int user_gesture_count_limit,
                                 ReferrerChain* out_referrer_chain));
};

class MockIntelligentScanDelegate : public IntelligentScanDelegate {
 public:
  MOCK_METHOD(bool,
              ShouldRequestIntelligentScan,
              (ClientPhishingRequest*),
              (override));
  MOCK_METHOD(ModelType, GetIntelligentScanModelType, (bool), (override));
  MOCK_METHOD(std::optional<base::UnguessableToken>,
              StartIntelligentScan,
              (std::string,
               std::string,
               std::optional<std::string>,
               IntelligentScanDoneCallback),
              (override));
  MOCK_METHOD(bool,
              CancelIntelligentScan,
              (const base::UnguessableToken&),
              (override));
  MOCK_METHOD(bool,
              ShouldShowScamWarning,
              (std::optional<IntelligentScanVerdict>),
              (override));
  MOCK_METHOD(void, OnScamWarningShown, (), (override));
};

bool GetRequestProto(const network::ResourceRequest& request,
                     RTLookupRequest* request_proto) {
  if (!request.request_body || !request.request_body->elements()) {
    return false;
  }

  // Supporting one DataElementBytes is sufficient here. If request
  // protos grow to need data pipes, we would need further test code
  // to read the contents of the pipe.
  const std::vector<network::DataElement>* elements =
      request.request_body->elements();
  if (elements->size() != 1 ||
      elements->at(0).type() !=
          network::mojom::DataElementDataView::Tag::kBytes) {
    return false;
  }
  return request_proto->ParseFromString(std::string(
      elements->at(0).As<network::DataElementBytes>().AsStringPiece()));
}

class MustRunInterceptor {
 public:
  MustRunInterceptor(network::TestURLLoaderFactory::Interceptor interceptor)
      : interceptor_(interceptor), has_run_(false) {}
  ~MustRunInterceptor() { EXPECT_TRUE(has_run_); }

  void Run(const network::ResourceRequest& resource_request) {
    has_run_ = true;
    interceptor_.Run(resource_request);
  }

  network::TestURLLoaderFactory::Interceptor GetCallback() {
    return base::BindRepeating(&MustRunInterceptor::Run,
                               base::Unretained(this));
  }

 private:
  network::TestURLLoaderFactory::Interceptor interceptor_;
  bool has_run_;
};

// Has same API as base::MockCallback<RTLookupResponseCallback>, but exposes
// Wait() to wait for method to be called.
class WaitableMockRTLookupResponseCallback {
 public:
  MOCK_METHOD3(Run, void(bool, bool, std::unique_ptr<RTLookupResponse>));

  void Wait() { run_loop_.Run(); }

  RTLookupResponseCallback Get() {
    return base::BindOnce(&WaitableMockRTLookupResponseCallback::RunInternal,
                          base::Unretained(this));
  }

 private:
  base::RunLoop run_loop_;

  void RunInternal(bool is_rt_lookup_successful,
                   bool is_cached_response,
                   std::unique_ptr<RTLookupResponse> response) {
    Run(is_rt_lookup_successful, is_cached_response, std::move(response));
    run_loop_.Quit();
  }
};

class MockDnsNetworkContext : public network::TestNetworkContext {
 public:
  void ResolveHost(
      network::mojom::HostResolverHostPtr host,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      network::mojom::ResolveHostParametersPtr optional_parameters,
      mojo::PendingRemote<network::mojom::ResolveHostClient> response_client)
      override {
    resolve_host_called_count_++;
    last_resolved_host_ = std::move(host);
    mojo::Remote<network::mojom::ResolveHostClient> client(
        std::move(response_client));

    if (simulate_timeout_) {
      // Keep the client alive to simulate a timeout without mojo disconnecting.
      pending_clients_.push_back(std::move(client));
      return;
    }

    if (simulated_error_ != net::OK) {
      client->OnComplete(simulated_error_,
                         net::ResolveErrorInfo(simulated_error_),
                         /*resolved_addresses=*/net::AddressList(),
                         /*alternative_endpoints=*/{});
      return;
    }

    net::IPAddress address_ipv4;
    CHECK(address_ipv4.AssignFromIPLiteral("192.168.1.1"));

    net::IPAddress address_ipv6;
    CHECK(address_ipv6.AssignFromIPLiteral("2001:db8::1"));

    std::vector<net::IPEndPoint> endpoints = {net::IPEndPoint(address_ipv4, 0),
                                              net::IPEndPoint(address_ipv6, 0)};

    client->OnComplete(net::OK, net::ResolveErrorInfo(net::OK),
                       net::AddressList(endpoints),
                       /*alternative_endpoints=*/{});
  }

  int resolve_host_called_count() const { return resolve_host_called_count_; }
  const network::mojom::HostResolverHost* last_resolved_host() const {
    return last_resolved_host_.get();
  }
  void ResetRecordedCalls() {
    resolve_host_called_count_ = 0;
    last_resolved_host_.reset();
  }
  void set_simulate_timeout(bool timeout) { simulate_timeout_ = timeout; }
  void set_simulated_error(net::Error error) { simulated_error_ = error; }

 private:
  int resolve_host_called_count_ = 0;
  network::mojom::HostResolverHostPtr last_resolved_host_;
  bool simulate_timeout_ = false;
  net::Error simulated_error_ = net::OK;
  std::vector<mojo::Remote<network::mojom::ResolveHostClient>> pending_clients_;
};

}  // namespace

class RealTimeUrlLookupServiceTest : public PlatformTest {
 public:
  void SetUp() override {
    HostContentSettingsMap::RegisterProfilePrefs(test_pref_service_.registry());
    safe_browsing::RegisterProfilePrefs(test_pref_service_.registry());
    PlatformTest::SetUp();

    test_shared_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);

    content_setting_map_ = new HostContentSettingsMap(
        &test_pref_service_, false /* is_off_the_record */,
        false /* store_last_modified */, false /* restore_session */,
        false /* should_record_metrics */);
    cache_manager_ = std::make_unique<VerdictCacheManager>(
        /*history_service=*/nullptr, content_setting_map_.get(),
        &test_pref_service_,
        /*sync_observer=*/nullptr);
    referrer_chain_provider_ = std::make_unique<MockReferrerChainProvider>();
    intelligent_scan_delegate_ =
        std::make_unique<MockIntelligentScanDelegate>();

    auto token_fetcher = std::make_unique<TestSafeBrowsingTokenFetcher>();
    raw_token_fetcher_ = token_fetcher->AsWeakPtr();
    rt_service_ = std::make_unique<RealTimeUrlLookupService>(
        test_shared_loader_factory_, cache_manager_.get(),
        base::BindRepeating(
            [](PrefService* pref_service) {
              ChromeUserPopulation population;
              population.set_user_population(
                  IsEnhancedProtectionEnabled(*pref_service)
                      ? ChromeUserPopulation::ENHANCED_PROTECTION
                  : IsExtendedReportingEnabled(*pref_service)
                      ? ChromeUserPopulation::EXTENDED_REPORTING
                      : ChromeUserPopulation::SAFE_BROWSING);
              population.set_profile_management_status(
                  ChromeUserPopulation::NOT_MANAGED);
              population.set_is_history_sync_enabled(true);
              population.set_is_under_advanced_protection(true);
              population.set_is_incognito(false);
              return population;
            },
            &test_pref_service_),
        &test_pref_service_, std::move(token_fetcher),
        base::BindRepeating(
            &RealTimeUrlLookupServiceTest::AreTokenFetchesConfiguredInClient,
            base::Unretained(this)),
        /*is_off_the_record=*/false,
        /*variations_service_getter=*/
        base::BindRepeating(
            []() -> variations::VariationsService* { return nullptr; }),
        base::BindRepeating(&RealTimeUrlLookupServiceTest::
                                GetMinAllowedTimestampForReferrerChains,
                            base::Unretained(this)),
        referrer_chain_provider_.get(),
        /*webui_delegate=*/nullptr, intelligent_scan_delegate_.get(),
        base::BindRepeating(
            [](RealTimeUrlLookupServiceTest* test)
                -> network::mojom::NetworkContext* {
              return &test->mock_network_context_;
            },
            base::Unretained(this)));
  }

  void TearDown() override {
    rt_service_->Shutdown();
    cache_manager_.reset();
    if (content_setting_map_) {
      content_setting_map_->ShutdownOnUIThread();
    }
  }

  bool CanCheckUrl(const GURL& url) { return rt_service_->CanCheckUrl(url); }
  bool IsInBackoffMode() { return rt_service_->IsInBackoffMode(); }
  bool CanSendRTSampleRequest() {
    return rt_service_->CanSendRTSampleRequest();
  }

  std::unique_ptr<RTLookupRequest> StartFillingRequestProto(
      const GURL& url,
      bool is_sampled_report,
      std::optional<internal::ReferringAppInfo> referring_app_info =
          std::nullopt) {
    base::test::TestFuture<std::unique_ptr<RTLookupRequest>> future;

    // Needed because these unittests all skip MaybeSendRequest()
    RealTimeUrlLookupServiceBase::PendingRTLookupRequestData request_data;
    rt_service_->pending_requests_.emplace(url, std::move(request_data));

    rt_service_->StartFillingRequestProto(
        url, is_sampled_report, SessionID::InvalidValue(), referring_app_info,
        future.GetCallback());
    auto request = future.Take();
    rt_service_->pending_requests_.erase(url);
    return request;
  }

  std::unique_ptr<RTLookupResponse> GetCachedRealTimeUrlVerdict(
      const GURL& url) {
    return rt_service_->GetCachedRealTimeUrlVerdict(url);
  }

  void MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::VerdictType verdict_type,
      RTLookupResponse::ThreatInfo::ThreatType threat_type,
      int cache_duration_sec,
      const std::string& cache_expression,
      RTLookupResponse::ThreatInfo::CacheExpressionMatchType
          cache_expression_match_type,
      std::optional<ClientSideDetectionType> client_side_detection_type =
          std::nullopt,
      std::vector<int> llama_trigger_rule_ids = {}) {
    RTLookupResponse response;
    RTLookupResponse::ThreatInfo* new_threat_info = response.add_threat_info();
    new_threat_info->set_verdict_type(verdict_type);
    new_threat_info->set_threat_type(threat_type);
    new_threat_info->set_cache_duration_sec(cache_duration_sec);
    new_threat_info->set_cache_expression_using_match_type(cache_expression);
    new_threat_info->set_cache_expression_match_type(
        cache_expression_match_type);
    if (client_side_detection_type.has_value()) {
      response.set_client_side_detection_type(*client_side_detection_type);
    }
    for (int rule_id : llama_trigger_rule_ids) {
      response.mutable_llama_forced_trigger_info()
          ->add_llama_trigger_rule_infos()
          ->set_llama_trigger_rule_id(rule_id);
    }
    rt_service_->MayBeCacheRealTimeUrlVerdict(response);
  }

  void SetUpRTLookupResponse(
      RTLookupResponse::ThreatInfo::VerdictType verdict_type,
      RTLookupResponse::ThreatInfo::ThreatType threat_type,
      int cache_duration_sec,
      const std::string& cache_expression,
      RTLookupResponse::ThreatInfo::CacheExpressionMatchType
          cache_expression_match_type,
      std::optional<ClientSideDetectionType> client_side_detection_type =
          std::nullopt,
      std::vector<int> llama_trigger_rule_ids = {}) {
    RTLookupResponse response;
    RTLookupResponse::ThreatInfo* new_threat_info = response.add_threat_info();
    RTLookupResponse::ThreatInfo threat_info;
    threat_info.set_verdict_type(verdict_type);
    threat_info.set_threat_type(threat_type);
    threat_info.set_cache_duration_sec(cache_duration_sec);
    threat_info.set_cache_expression_using_match_type(cache_expression);
    threat_info.set_cache_expression_match_type(cache_expression_match_type);
    *new_threat_info = threat_info;
    if (client_side_detection_type.has_value()) {
      response.set_client_side_detection_type(*client_side_detection_type);
    }
    for (int rule_id : llama_trigger_rule_ids) {
      response.mutable_llama_forced_trigger_info()
          ->add_llama_trigger_rule_infos()
          ->set_llama_trigger_rule_id(rule_id);
    }
    std::string expected_response_str;
    response.SerializeToString(&expected_response_str);
    test_url_loader_factory_.AddResponse(kRealTimeLookupUrlPrefix,
                                         expected_response_str);
  }

  void SetUpFailureResponse(net::HttpStatusCode http_status,
                            net::Error net_error = net::OK) {
    test_url_loader_factory_.ClearResponses();
    auto head = network::CreateURLResponseHead(http_status);
    network::URLLoaderCompletionStatus status(net_error);
    test_url_loader_factory_.AddResponse(GURL(kRealTimeLookupUrlPrefix),
                                         std::move(head), "", status);
  }

  RealTimeUrlLookupService* rt_service() { return rt_service_.get(); }

  void DisableTokenFetchesInClient() {
    token_fetches_configured_in_client_ = false;
  }

  void EnableMbb() {
    unified_consent::UnifiedConsentService::RegisterPrefs(
        test_pref_service_.registry());
    test_pref_service_.SetUserPref(
        unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled,
        std::make_unique<base::Value>(true));
  }

  void EnableExtendedReporting() {
    feature_list_.InitAndDisableFeature(
        safe_browsing::kExtendedReportingRemovePrefDependency);
    EnableMbb();
    test_pref_service_.SetUserPref(prefs::kSafeBrowsingEnabled,
                                   std::make_unique<base::Value>(true));
    test_pref_service_.SetUserPref(prefs::kSafeBrowsingScoutReportingEnabled,
                                   std::make_unique<base::Value>(true));
  }

  void EnableRealTimeUrlLookup(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features) {
    EnableMbb();
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void EnableRealTimeUrlLookupWithParameters(
      const std::vector<base::test::FeatureRefAndParams>&
          enabled_features_and_params,
      const std::vector<base::test::FeatureRef>& disabled_features) {
    EnableMbb();
    feature_list_.InitWithFeaturesAndParameters(enabled_features_and_params,
                                                disabled_features);
  }

  void EnableTokenFetchesInClient() {
    token_fetches_configured_in_client_ = true;
  }

  void FulfillAccessTokenRequest(std::string token) {
    CHECK(raw_token_fetcher_);
    raw_token_fetcher_->RunAccessTokenCallback(token);
  }

  TestSafeBrowsingTokenFetcher* raw_token_fetcher() {
    return raw_token_fetcher_.get();
  }

  bool AreTokenFetchesConfiguredInClient(
      bool user_has_enabled_extended_protection) {
    return token_fetches_configured_in_client_;
  }

  base::Time GetMinAllowedTimestampForReferrerChains() {
    return min_allowed_timestamp_for_referrer_chains_;
  }

  void SetMinAllowedTimestampForReferrerChains(base::Time timestamp) {
    min_allowed_timestamp_for_referrer_chains_ = timestamp;
  }

  std::unique_ptr<ReferrerChainEntry> CreateReferrerChainEntry(
      const std::string& url,
      const std::string& main_frame_url,
      const std::string& referrer_url,
      const std::string& referrer_main_frame_url,
      const double navigation_time_msec) {
    std::unique_ptr<ReferrerChainEntry> referrer_chain_entry =
        std::make_unique<ReferrerChainEntry>();
    referrer_chain_entry->set_url(url);
    if (!main_frame_url.empty()) {
      referrer_chain_entry->set_main_frame_url(main_frame_url);
    }
    referrer_chain_entry->set_referrer_url(referrer_url);
    if (!referrer_main_frame_url.empty()) {
      referrer_chain_entry->set_referrer_main_frame_url(
          referrer_main_frame_url);
    }
    referrer_chain_entry->set_navigation_time_msec(navigation_time_msec);
    return referrer_chain_entry;
  }

  ChromeUserPopulation::PageLoadToken CreatePageLoadToken(
      std::string token_value) {
    ChromeUserPopulation::PageLoadToken token;
    token.set_token_source(
        ChromeUserPopulation::PageLoadToken::CLIENT_GENERATION);
    token.set_token_time_msec(base::Time::Now().InMillisecondsSinceUnixEpoch());
    token.set_token_value(token_value);
    return token;
  }

  void RunSimpleFailingRequest(const GURL& url) {
    SetUpFailureResponse(net::HTTP_INTERNAL_SERVER_ERROR);
    base::MockCallback<network::TestURLLoaderFactory::Interceptor>
        request_callback;
    test_url_loader_factory_.SetInterceptor(request_callback.Get());
    WaitableMockRTLookupResponseCallback response_callback;
    EXPECT_CALL(request_callback, Run(_)).Times(1);
    EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                       /* is_cached_response */ false, _));
    rt_service()->StartLookup(url, response_callback.Get(),
                              base::SequencedTaskRunner::GetCurrentDefault(),
                              SessionID::InvalidValue(),
                              /*referring_app_info=*/std::nullopt);
    response_callback.Wait();
  }

  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
  std::unique_ptr<RealTimeUrlLookupService> rt_service_;
  std::unique_ptr<VerdictCacheManager> cache_manager_;
  scoped_refptr<HostContentSettingsMap> content_setting_map_;
  bool token_fetches_configured_in_client_ = false;
  base::Time min_allowed_timestamp_for_referrer_chains_ = base::Time::Min();
  base::WeakPtr<TestSafeBrowsingTokenFetcher> raw_token_fetcher_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  sync_preferences::TestingPrefServiceSyncable test_pref_service_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<MockReferrerChainProvider> referrer_chain_provider_;
  std::unique_ptr<MockIntelligentScanDelegate> intelligent_scan_delegate_;
  MockDnsNetworkContext mock_network_context_;
};

class RealTimeUrlLookupServiceStartFillingRequestProtoTest
    : public RealTimeUrlLookupServiceTest,
      public ::testing::WithParamInterface<bool> {
 public:
  RealTimeUrlLookupServiceStartFillingRequestProtoTest() {
    feature_list_.InitWithFeatureState(kSafeBrowsingWaitForDnsForRealTimeLookup,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         RealTimeUrlLookupServiceStartFillingRequestProtoTest,
                         ::testing::Bool());

TEST_P(RealTimeUrlLookupServiceStartFillingRequestProtoTest,
       StartFillingRequestProto) {
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  GURL url("http://example.com/");

  bool include_entry_url = true;
  bool url_removed_by_policy = false;
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillRepeatedly([&](const GURL& event_url, int user_gesture_count_limit,
                          ReferrerChain* out_referrer_chain) {
        ReferrerChainEntry* entry = out_referrer_chain->Add();
        if (include_entry_url) {
          entry->set_url(event_url.spec());
        }
        if (url_removed_by_policy) {
          entry->set_is_url_removed_by_policy(true);
        }
        return ReferrerChainProvider::SUCCESS;
      });

  for (size_t i = 0; i < 2; i++) {
    // Also verify DNS still runs when only a non-url field (e.g. referrer_url)
    // was allowlisted.
    url_removed_by_policy = (i == 1);
    mock_network_context_.ResetRecordedCalls();
    auto result =
        StartFillingRequestProto(url, /*is_sampled_report=*/i % 2 == 0);
    ASSERT_TRUE(result);
    EXPECT_EQ(url, result->url());

    // kSafeBrowsingWaitForDnsForRealTimeLookup path
    if (GetParam()) {
      EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 1);
      ASSERT_TRUE(mock_network_context_.last_resolved_host());
      ASSERT_TRUE(
          mock_network_context_.last_resolved_host()->is_scheme_host_port());
      EXPECT_EQ(
          mock_network_context_.last_resolved_host()->get_scheme_host_port(),
          url::SchemeHostPort(url));
      ASSERT_EQ(result->referrer_chain_size(), 1);
      ASSERT_EQ(result->referrer_chain(0).ip_addresses_size(), 1);
      EXPECT_EQ(result->referrer_chain(0).ip_addresses(0), "192.168.1.1");
    } else {
      EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 0);
    }

    if (i % 2 == 0) {
      EXPECT_EQ(/* sampled report */ 2, result->report_type());
    } else {
      EXPECT_EQ(/* full report */ 1, result->report_type());
    }
    EXPECT_EQ(RTLookupRequest::NAVIGATION, result->lookup_type());
    EXPECT_EQ(ChromeUserPopulation::ENHANCED_PROTECTION,
              result->population().user_population());
    EXPECT_EQ(1, result->frame_type());

    // The value of is_history_sync_enabled() should reflect that of the
    // callback passed in by the client, which in this case is true.
    EXPECT_TRUE(result->population().is_history_sync_enabled());
    EXPECT_EQ(ChromeUserPopulation::NOT_MANAGED,
              result->population().profile_management_status());
#if BUILDFLAG(FULL_SAFE_BROWSING)
    EXPECT_TRUE(result->population().is_under_advanced_protection());
#endif
  }

  // Non-HTTP(S) URLs (such as chrome:// in enterprise lookups) should skip DNS.
  url_removed_by_policy = false;
  mock_network_context_.ResetRecordedCalls();
  ASSERT_TRUE(StartFillingRequestProto(GURL("chrome://settings"),
                                       /*is_sampled_report=*/false));
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 0);

  // Entry url cleared by policy should skip DNS.
  include_entry_url = false;
  url_removed_by_policy = true;
  mock_network_context_.ResetRecordedCalls();
  auto stripped_result =
      StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_TRUE(stripped_result);
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 0);
  ASSERT_EQ(stripped_result->referrer_chain_size(), 1);
  EXPECT_EQ(stripped_result->referrer_chain(0).ip_addresses_size(), 0);

  // MBB-only users should not resolve DNS even when the feature is enabled.
  include_entry_url = true;
  url_removed_by_policy = false;
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::STANDARD_PROTECTION);
  EnableMbb();
  mock_network_context_.ResetRecordedCalls();
  auto mbb_result = StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_TRUE(mbb_result);
  EXPECT_EQ(ChromeUserPopulation::SAFE_BROWSING,
            mbb_result->population().user_population());
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 0);
  ASSERT_EQ(mbb_result->referrer_chain_size(), 1);
  EXPECT_EQ(mbb_result->referrer_chain(0).ip_addresses_size(), 0);
}

TEST_F(RealTimeUrlLookupServiceTest, DnsResolutionFails) {
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSafeBrowsingWaitForDnsForRealTimeLookup);
  mock_network_context_.set_simulated_error(net::ERR_NAME_NOT_RESOLVED);

  GURL url("http://example.com/");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillRepeatedly([](const GURL& event_url, int user_gesture_count_limit,
                         ReferrerChain* out_referrer_chain) {
        out_referrer_chain->Add()->set_url(event_url.spec());
        return ReferrerChainProvider::SUCCESS;
      });

  base::HistogramTester histogram_tester;
  auto result = StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_TRUE(result);
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 1);
  ASSERT_EQ(result->referrer_chain_size(), 1);
  // IP addresses should be empty since DNS failed.
  EXPECT_EQ(result->referrer_chain(0).ip_addresses_size(), 0);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.RT.DnsResolution.Result",
      RealTimeUrlLookupServiceBase::DnsResolutionResult::kError, 1);
  histogram_tester.ExpectTotalCount("SafeBrowsing.RT.DnsResolution.Time", 1);
}

TEST_F(RealTimeUrlLookupServiceTest, DnsResolutionTimesOut) {
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSafeBrowsingWaitForDnsForRealTimeLookup);
  mock_network_context_.set_simulate_timeout(true);

  GURL url("http://example.com/");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillRepeatedly([](const GURL& event_url, int user_gesture_count_limit,
                         ReferrerChain* out_referrer_chain) {
        out_referrer_chain->Add()->set_url(event_url.spec());
        return ReferrerChainProvider::SUCCESS;
      });

  base::HistogramTester histogram_tester;
  auto result = StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_TRUE(result);
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 1);
  ASSERT_EQ(result->referrer_chain_size(), 1);
  // IP addresses should be empty since DNS timed out.
  EXPECT_EQ(result->referrer_chain(0).ip_addresses_size(), 0);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.RT.DnsResolution.Result",
      RealTimeUrlLookupServiceBase::DnsResolutionResult::kTimeout, 1);
  histogram_tester.ExpectTotalCount("SafeBrowsing.RT.DnsResolution.Time", 1);
}

TEST_F(RealTimeUrlLookupServiceTest, DnsResolutionSkipped) {
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSafeBrowsingWaitForDnsForRealTimeLookup);
  mock_network_context_.set_simulated_error(net::ERR_DNS_DIRECT_ONLY);

  GURL url("http://example.com/");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillRepeatedly([](const GURL& event_url, int user_gesture_count_limit,
                         ReferrerChain* out_referrer_chain) {
        out_referrer_chain->Add()->set_url(event_url.spec());
        return ReferrerChainProvider::SUCCESS;
      });

  base::HistogramTester histogram_tester;
  auto result = StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_TRUE(result);
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 1);
  ASSERT_EQ(result->referrer_chain_size(), 1);
  // IP addresses should be empty since DNS was skipped.
  EXPECT_EQ(result->referrer_chain(0).ip_addresses_size(), 0);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.RT.DnsResolution.Result",
      RealTimeUrlLookupServiceBase::DnsResolutionResult::kSkipped, 1);
  histogram_tester.ExpectTotalCount("SafeBrowsing.RT.DnsResolution.Time", 1);
}

class RealTimeUrlLookupServiceWithDmToken : public RealTimeUrlLookupService {
 public:
  using RealTimeUrlLookupService::RealTimeUrlLookupService;
  std::optional<std::string> GetDMTokenString() const override {
    return "dummy-dm-token";
  }
  bool CanIncludeIpAddressesInReferrerChain() const override { return true; }
};

TEST_F(RealTimeUrlLookupServiceTest, LocalIpAndDnsResolutionCompletes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSafeBrowsingWaitForDnsForRealTimeLookup);

  auto token_fetcher = std::make_unique<TestSafeBrowsingTokenFetcher>();
  raw_token_fetcher_ = token_fetcher->AsWeakPtr();
  rt_service_ = std::make_unique<RealTimeUrlLookupServiceWithDmToken>(
      test_shared_loader_factory_, cache_manager_.get(),
      base::BindRepeating(
          [](PrefService* pref_service) {
            ChromeUserPopulation population;
            population.set_user_population(
                IsEnhancedProtectionEnabled(*pref_service)
                    ? ChromeUserPopulation::ENHANCED_PROTECTION
                : IsExtendedReportingEnabled(*pref_service)
                    ? ChromeUserPopulation::EXTENDED_REPORTING
                    : ChromeUserPopulation::SAFE_BROWSING);
            population.set_profile_management_status(
                ChromeUserPopulation::NOT_MANAGED);
            population.set_is_history_sync_enabled(true);
            population.set_is_under_advanced_protection(true);
            population.set_is_incognito(false);
            return population;
          },
          &test_pref_service_),
      &test_pref_service_, std::move(token_fetcher),
      base::BindRepeating(
          &RealTimeUrlLookupServiceTest::AreTokenFetchesConfiguredInClient,
          base::Unretained(this)),
      /*is_off_the_record=*/false,
      /*variations_service_getter=*/
      base::BindRepeating(
          []() -> variations::VariationsService* { return nullptr; }),
      base::BindRepeating(&RealTimeUrlLookupServiceTest::
                              GetMinAllowedTimestampForReferrerChains,
                          base::Unretained(this)),
      referrer_chain_provider_.get(),
      /*webui_delegate=*/nullptr, intelligent_scan_delegate_.get(),
      base::BindRepeating(
          [](RealTimeUrlLookupServiceTest* test)
              -> network::mojom::NetworkContext* {
            return &test->mock_network_context_;
          },
          base::Unretained(this)));

  GURL url("http://example.com/");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillRepeatedly([](const GURL& event_url, int user_gesture_count_limit,
                         ReferrerChain* out_referrer_chain) {
        out_referrer_chain->Add()->set_url(event_url.spec());
        return ReferrerChainProvider::SUCCESS;
      });

  base::HistogramTester histogram_tester;
  auto result = StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_TRUE(result);
  EXPECT_EQ(mock_network_context_.resolve_host_called_count(), 1);
  ASSERT_EQ(result->referrer_chain_size(), 1);
  // IP addresses should be populated.
  ASSERT_EQ(result->referrer_chain(0).ip_addresses_size(), 1);
  EXPECT_EQ(result->referrer_chain(0).ip_addresses(0), "192.168.1.1");

  // TODO(crbug.com/394602691): Remove Android build exclusion once IP address
  // support becomes a requirement for Android devices.
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(result->local_ips().empty());
#endif

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.RT.DnsResolution.Result",
      RealTimeUrlLookupServiceBase::DnsResolutionResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount("SafeBrowsing.RT.DnsResolution.Time", 1);
}

TEST_F(RealTimeUrlLookupServiceTest, TestFillReferringAppInfo) {
  EnableRealTimeUrlLookup({}, {});
  struct {
    bool is_enhanced_protection;
    bool has_referring_webapk_start_url;
    bool expect_has_referring_app_info;
    bool expect_has_referring_webapk;
  } kTestCases[] = {
      {
          .is_enhanced_protection = true,
          .has_referring_webapk_start_url = true,
          .expect_has_referring_app_info = true,
          .expect_has_referring_webapk = true,
      },
      {
          .is_enhanced_protection = true,
          .has_referring_webapk_start_url = false,
          .expect_has_referring_app_info = true,
          .expect_has_referring_webapk = false,
      },
      {
          .is_enhanced_protection = false,
          .has_referring_webapk_start_url = true,
          .expect_has_referring_app_info = false,
          .expect_has_referring_webapk = false,
      },
      {
          .is_enhanced_protection = false,
          .has_referring_webapk_start_url = false,
          .expect_has_referring_app_info = false,
          .expect_has_referring_webapk = false,
      },
  };
  GURL url("https://example.test");
  GURL webapk_start_url("https://webapp.test");
  GURL webapk_manifest_id("https://webapp.test/id");
  for (const auto& test_case : kTestCases) {
    SetSafeBrowsingState(&test_pref_service_,
                         test_case.is_enhanced_protection
                             ? SafeBrowsingState::ENHANCED_PROTECTION
                             : SafeBrowsingState::STANDARD_PROTECTION);
    internal::ReferringAppInfo referring_app_info;
    if (test_case.has_referring_webapk_start_url) {
      referring_app_info.referring_webapk_start_url = webapk_start_url;
      referring_app_info.referring_webapk_manifest_id = webapk_manifest_id;
    }
    for (bool is_sampled_report : {true, false}) {
      SCOPED_TRACE(base::StringPrintf(
          "is_enhanced_protection: %d; has_referring_webapk_start_url: %d; "
          "is_sampled_report: %d",
          test_case.is_enhanced_protection,
          test_case.has_referring_webapk_start_url, is_sampled_report));
      auto result =
          StartFillingRequestProto(url, is_sampled_report, referring_app_info);
      EXPECT_EQ(result->has_referring_app_info(),
                test_case.expect_has_referring_app_info);
      if (result->has_referring_app_info()) {
        EXPECT_EQ(result->referring_app_info().has_referring_webapk(),
                  test_case.expect_has_referring_webapk);
      }
      if (test_case.expect_has_referring_webapk) {
        EXPECT_EQ(
            result->referring_app_info().referring_webapk().start_url_origin(),
            "webapp.test");
        EXPECT_EQ(
            result->referring_app_info().referring_webapk().id_or_start_path(),
            "id");
      }
    }
  }
}

TEST_F(RealTimeUrlLookupServiceTest, TestFillLlamaForcedTriggerCapability) {
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  struct {
    IntelligentScanDelegate::ModelType model_type;
    IntelligentScanModelType expected_proto_model_type;
  } kTestCases[] = {
      {IntelligentScanDelegate::ModelType::kNotSupportedOnDevice,
       IntelligentScanModelType::NOT_SUPPORTED},
      {IntelligentScanDelegate::ModelType::kNotSupportedServerSide,
       IntelligentScanModelType::NOT_SUPPORTED},
      {IntelligentScanDelegate::ModelType::kOnDevice,
       IntelligentScanModelType::ON_DEVICE_MODEL},
      {IntelligentScanDelegate::ModelType::kServerSide,
       IntelligentScanModelType::SERVER_SIDE_MODEL},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(base::StringPrintf("model_type: %d",
                                    static_cast<int>(test_case.model_type)));
    EXPECT_CALL(*intelligent_scan_delegate_, GetIntelligentScanModelType(_))
        .WillOnce(Return(test_case.model_type));
    auto result = StartFillingRequestProto(GURL("http://example.com/"),
                                           /*is_sampled_report=*/false);
    EXPECT_EQ(result->llama_forced_trigger_capability().supported_model_type(),
              test_case.expected_proto_model_type);
  }
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestFillLlamaForcedTriggerCapability_EnhancedProtectionDisabled) {
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::STANDARD_PROTECTION);
  EXPECT_CALL(*intelligent_scan_delegate_, GetIntelligentScanModelType(_))
      .Times(0);
  auto result = StartFillingRequestProto(GURL("http://example.com/"),
                                         /*is_sampled_report=*/false);
  EXPECT_EQ(result->llama_forced_trigger_capability().supported_model_type(),
            IntelligentScanModelType::NOT_SUPPORTED);
}

TEST_F(RealTimeUrlLookupServiceTest, TestSanitizeURL) {
  struct SanitizeUrlCase {
    const char* url;
    const char* expected_url;
  } sanitize_url_cases[] = {
      {"http://example.com/", "http://example.com/"},
      {"http://user:pass@example.com/", "http://example.com/"},
      {"http://%123:bar@example.com/", "http://example.com/"},
      {"http://example.com/abc#123", "http://example.com/abc#123"}};
  for (auto& sanitize_url_case : sanitize_url_cases) {
    GURL url(sanitize_url_case.url);
    auto result = RealTimeUrlLookupServiceBase::SanitizeURL(url);
    EXPECT_EQ(sanitize_url_case.expected_url, result);
  }
}

TEST_F(RealTimeUrlLookupServiceTest, TestFillPageLoadToken_FeatureEnabled) {
  GURL url(kTestUrl);
  GURL subframe_url(kTestSubframeUrl);

  cache_manager_->SetPageLoadTokenForTesting(
      url, CreatePageLoadToken("url_page_load_token"));
  auto request = StartFillingRequestProto(url, /*is_sampled_report=*/false);
  ASSERT_EQ(1, request->population().page_load_tokens_size());
  // The token should be re-generated for the mainframe URL.
  EXPECT_NE("url_page_load_token",
            request->population().page_load_tokens(0).token_value());
  EXPECT_EQ(ChromeUserPopulation::PageLoadToken::CLIENT_GENERATION,
            request->population().page_load_tokens(0).token_source());
}

TEST_F(RealTimeUrlLookupServiceTest, TestGetSBThreatTypeForRTThreatType) {
  using enum SBThreatType;

  EXPECT_EQ(SB_THREAT_TYPE_URL_MALWARE,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::WEB_MALWARE,
                RTLookupResponse::ThreatInfo::DANGEROUS));
  EXPECT_EQ(SB_THREAT_TYPE_URL_PHISHING,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING,
                RTLookupResponse::ThreatInfo::DANGEROUS));
  EXPECT_EQ(SB_THREAT_TYPE_URL_UNWANTED,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::UNWANTED_SOFTWARE,
                RTLookupResponse::ThreatInfo::DANGEROUS));
  EXPECT_EQ(SB_THREAT_TYPE_BILLING,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::UNCLEAR_BILLING,
                RTLookupResponse::ThreatInfo::DANGEROUS));
  EXPECT_EQ(SB_THREAT_TYPE_MANAGED_POLICY_BLOCK,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::MANAGED_POLICY,
                RTLookupResponse::ThreatInfo::DANGEROUS));
  EXPECT_EQ(SB_THREAT_TYPE_MANAGED_POLICY_WARN,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::MANAGED_POLICY,
                RTLookupResponse::ThreatInfo::WARN));
  EXPECT_EQ(SB_THREAT_TYPE_SAFE,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::MANAGED_POLICY,
                RTLookupResponse::ThreatInfo::SAFE));
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kSuspiciousSiteWarnings);
    EXPECT_EQ(SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE,
              RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                  RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING,
                  RTLookupResponse::ThreatInfo::WARN));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kSuspiciousSiteWarnings);
    EXPECT_EQ(SB_THREAT_TYPE_SAFE,
              RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                  RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING,
                  RTLookupResponse::ThreatInfo::WARN));
  }
  EXPECT_EQ(SB_THREAT_TYPE_SAFE,
            RealTimeUrlLookupServiceBase::GetSBThreatTypeForRTThreatType(
                RTLookupResponse::ThreatInfo::UNWANTED_SOFTWARE,
                RTLookupResponse::ThreatInfo::WARN));
}

TEST_F(RealTimeUrlLookupServiceTest, TestCanCheckUrl) {
  struct CanCheckUrlCases {
    const char* url;
    bool can_check;
  } can_check_url_cases[] = {
      {"ftp://example.test/path", false}, {"http://localhost/path", false},
      {"http://127.0.0.1/path", false},   {"http://127.0.0.1:2222/path", false},
      {"http://192.168.1.1/path", false}, {"http://172.16.2.2/path", false},
      {"http://10.1.1.9/path", false},    {"http://10.1.1.0xG/path", true},
      {"http://example.test/path", true}, {"http://nodothost/path", false},
      {"http://x.x/shorthost", false}};
  for (auto& can_check_url_case : can_check_url_cases) {
    GURL url(can_check_url_case.url);
    bool expected_can_check = can_check_url_case.can_check;
    EXPECT_EQ(expected_can_check, CanCheckUrl(url));
  }
}

TEST_F(RealTimeUrlLookupServiceTest, TestCacheNotInCacheManager) {
  GURL url("https://a.example.test/path1/path2");
  ASSERT_EQ(nullptr, GetCachedRealTimeUrlVerdict(url));
}

TEST_F(RealTimeUrlLookupServiceTest, TestCacheInCacheManager) {
  GURL url("https://a.example.test/path1/path2");
  MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::DANGEROUS,
      RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
      "a.example.test/path1/path2",
      RTLookupResponse::ThreatInfo::COVERING_MATCH);

  std::unique_ptr<RTLookupResponse> cache_response =
      GetCachedRealTimeUrlVerdict(url);
  ASSERT_NE(nullptr, cache_response);
  EXPECT_EQ(RTLookupResponse::ThreatInfo::DANGEROUS,
            cache_response->threat_info(0).verdict_type());
  EXPECT_EQ(RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING,
            cache_response->threat_info(0).threat_type());
}

TEST_F(RealTimeUrlLookupServiceTest, TestStartLookup_PendingRequestForSameUrl) {
  base::HistogramTester histograms;
  EnableRealTimeUrlLookup({}, {});
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  // Only one network request should be made.
  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(1);

  WaitableMockRTLookupResponseCallback response_callback_1;
  rt_service()->StartLookup(url, response_callback_1.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  WaitableMockRTLookupResponseCallback response_callback_2;
  rt_service()->StartLookup(url, response_callback_2.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  // Expect both callbacks to be invoked.
  EXPECT_CALL(response_callback_1, Run(/* is_rt_lookup_successful */ true,
                                       /* is_cached_response */ false, _));
  EXPECT_CALL(response_callback_2, Run(/* is_rt_lookup_successful */ true,
                                       /* is_cached_response */ false, _));

  response_callback_1.Wait();
  response_callback_2.Wait();

  // The first request is considered not concurrent, the second one is.
  histograms.ExpectBucketCount("SafeBrowsing.RT.Request.Concurrent",
                               /* sample */ false,
                               /* expected_count */ 1);
  histograms.ExpectBucketCount("SafeBrowsing.RT.Request.Concurrent",
                               /* sample */ true,
                               /* expected_count */ 1);
}

TEST_F(RealTimeUrlLookupServiceTest, StartLookupImmediatelyAfterResponse) {
  EnableRealTimeUrlLookup({}, {});
  const GURL url(kTestUrl);
  using ThreatInfo = RTLookupResponse::ThreatInfo;
  SetUpRTLookupResponse(ThreatInfo::SAFE, ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/", ThreatInfo::EXACT_MATCH);

  auto task_runner = base::SequencedTaskRunner::GetCurrentDefault();
  WaitableMockRTLookupResponseCallback first_response;
  WaitableMockRTLookupResponseCallback second_response;
  EXPECT_CALL(first_response, Run(true, /*is_cached_response=*/false, _));
  EXPECT_CALL(second_response, Run(true, /*is_cached_response=*/true, _));

  // Start the next lookup immediately after completion, without draining tasks
  // posted by the completion handler.
  base::StatisticsRecorder::HistogramWaiter response_received(
      "SafeBrowsing.RT.IsLookupSuccessful");
  rt_service()->StartLookup(url, first_response.Get(), task_runner,
                            SessionID::InvalidValue(), std::nullopt);
  response_received.Wait();
  rt_service()->StartLookup(url, second_response.Get(), task_runner,
                            SessionID::InvalidValue(), std::nullopt);

  first_response.Wait();
  second_response.Wait();
  EXPECT_EQ(1u, test_url_loader_factory_.total_requests());
}

TEST_F(RealTimeUrlLookupServiceTest, ShutdownWhileCachingLookupResponse) {
  EnableRealTimeUrlLookup({}, {});
  using ThreatInfo = RTLookupResponse::ThreatInfo;
  SetUpRTLookupResponse(ThreatInfo::SAFE, ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/", ThreatInfo::EXACT_MATCH);

  base::RunLoop run_loop;
  content_settings::MockObserver observer;
  base::ScopedObservation<HostContentSettingsMap, content_settings::Observer>
      observation(&observer);
  observation.Observe(content_setting_map_.get());
  EXPECT_CALL(observer,
              OnContentSettingChanged(
                  _, _, ContentSettingsType::SAFE_BROWSING_URL_CHECK_DATA))
      .WillOnce([this, &run_loop] {
        rt_service()->Shutdown();
        run_loop.Quit();
      });

  auto response_task_runner =
      base::MakeRefCounted<base::TestSimpleTaskRunner>();
  rt_service()->StartLookup(GURL(kTestUrl), base::DoNothing(),
                            response_task_runner, SessionID::InvalidValue(),
                            std::nullopt);
  run_loop.Run();
  EXPECT_FALSE(response_task_runner->HasPendingTask());
}

TEST_F(RealTimeUrlLookupServiceTest, TestStartLookup_ResponseIsAlreadyCached) {
  base::HistogramTester histograms;
  GURL url(kTestUrl);
  MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::DANGEROUS,
      RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60, "example.test/",
      RTLookupResponse::ThreatInfo::COVERING_MATCH,
      ClientSideDetectionType::FORCE_REQUEST,
      /*llama_trigger_rule_ids=*/{12});

  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(0);

  WaitableMockRTLookupResponseCallback response_callback;
  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ true, _));

  response_callback.Wait();

  // This metric is not recorded because the response is obtained from the
  // cache.
  histograms.ExpectUniqueSample("SafeBrowsing.RT.ThreatInfoSize",
                                /* sample */ 0,
                                /* expected_count */ 0);
  histograms.ExpectTotalCount("SafeBrowsing.RT.Response.LlamaTriggerRuleId", 0);

  // No requests were sent.
  histograms.ExpectTotalCount("SafeBrowsing.RT.Request.Concurrent", 0);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestStartLookup_PingWithTokenUpdatesEsbProtegoPingWithTokenLastLogTime) {
  base::HistogramTester histograms;
  EnableRealTimeUrlLookup({}, {});
  EnableTokenFetchesInClient();
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback callback;
  rt_service()->StartLookup(
      url, callback.Get(), base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  FulfillAccessTokenRequest("access_token_string");
  callback.Wait();

  EXPECT_EQ(test_pref_service_.GetTime(
                prefs::kSafeBrowsingEsbProtegoPingWithTokenLastLogTime),
            base::Time::Now());

  // Only one not-concurent request is sent.
  histograms.ExpectUniqueSample("SafeBrowsing.RT.Request.Concurrent",
                                /* sample */ false,
                                /* expected_count */ 1);
}

TEST_F(
    RealTimeUrlLookupServiceTest,
    TestStartLookup_PingWithoutTokenSetsEsbProtegoPingWithoutTokenLastLogTime) {
  EnableRealTimeUrlLookup({}, {});
  DisableTokenFetchesInClient();
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback callback;
  rt_service()->StartLookup(
      url, callback.Get(), base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  callback.Wait();

  EXPECT_EQ(test_pref_service_.GetTime(
                prefs::kSafeBrowsingEsbProtegoPingWithoutTokenLastLogTime),
            base::Time::Now());
}

TEST_F(
    RealTimeUrlLookupServiceTest,
    TestStartLookup_DoesNotSetEsbProtegoPingWithTokenLastLogTimeWhenCacheIsHit) {
  EnableRealTimeUrlLookup({}, {});
  EnableTokenFetchesInClient();
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  GURL url(kTestUrl);
  MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::DANGEROUS,
      RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60, "example.test/",
      RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback callback;
  rt_service()->StartLookup(
      url, callback.Get(), base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  callback.Wait();

  EXPECT_EQ(test_pref_service_.GetTime(
                prefs::kSafeBrowsingEsbProtegoPingWithTokenLastLogTime),
            base::Time());
}

TEST_F(
    RealTimeUrlLookupServiceTest,
    TestStartLookup_DoesNotSetEsbProtegoPingWithoutTokenLastLogTimeWhenCacheIsHit) {
  EnableRealTimeUrlLookup({}, {});
  DisableTokenFetchesInClient();
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);

  GURL url(kTestUrl);
  MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::DANGEROUS,
      RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60, "example.test/",
      RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback callback;
  rt_service()->StartLookup(
      url, callback.Get(), base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  callback.Wait();

  EXPECT_EQ(test_pref_service_.GetTime(
                prefs::kSafeBrowsingEsbProtegoPingWithoutTokenLastLogTime),
            base::Time());
}

TEST_F(
    RealTimeUrlLookupServiceTest,
    TestStartLookup_DoesNotSetEsbProtegoPingWithTokenLastLogTimeWhenEsbIsDisabled) {
  EnableRealTimeUrlLookup({}, {});
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::STANDARD_PROTECTION);
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback callback;
  rt_service()->StartLookup(
      url, callback.Get(), base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  FulfillAccessTokenRequest("access_token_string");
  callback.Wait();

  EXPECT_EQ(test_pref_service_.GetTime(
                prefs::kSafeBrowsingEsbProtegoPingWithTokenLastLogTime),
            base::Time());
}

TEST_F(
    RealTimeUrlLookupServiceTest,
    TestStartLookup_DoesNotSetEsbProtegoPingWithoutTokenLastLogTimeWhenEsbIsDisabled) {
  EnableRealTimeUrlLookup({}, {});
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::STANDARD_PROTECTION);
  DisableTokenFetchesInClient();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback callback;
  rt_service()->StartLookup(
      url, callback.Get(), base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  FulfillAccessTokenRequest("access_token_string");
  callback.Wait();

  EXPECT_EQ(test_pref_service_.GetTime(
                prefs::kSafeBrowsingEsbProtegoPingWithoutTokenLastLogTime),
            base::Time());
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestStartLookup_AttachTokenWhenWithTokenIsEnabled) {
  base::HistogramTester histograms;
  EnableRealTimeUrlLookup({}, {});
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH,
                        ClientSideDetectionType::FORCE_REQUEST,
                        /*llama_trigger_rule_ids=*/{12, 13});

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_FALSE(request_proto.has_dm_token());
        EXPECT_FALSE(request_proto.has_email());
        EXPECT_FALSE(request_proto.has_content_area_account_email());
        EXPECT_FALSE(request_proto.has_browser_dm_token());
        EXPECT_FALSE(request_proto.has_profile_dm_token());
        EXPECT_FALSE(request_proto.has_client_reporting_metadata());
        EXPECT_TRUE(request_proto.local_ips().empty());
        // Cookies should still be included when token is set.
        EXPECT_EQ(request.credentials_mode,
                  network::mojom::CredentialsMode::kInclude);
        EXPECT_THAT(
            request.headers.GetHeader(net::HttpRequestHeaders::kAuthorization),
            testing::Optional(std::string("Bearer access_token_string")));
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  EXPECT_TRUE(raw_token_fetcher()->WasStartCalled());
  FulfillAccessTokenRequest("access_token_string");
  EXPECT_CALL(*raw_token_fetcher(), OnInvalidAccessToken(_)).Times(0);
  response_callback.Wait();

  // Check the response is cached.
  std::unique_ptr<RTLookupResponse> cache_response =
      GetCachedRealTimeUrlVerdict(url);
  EXPECT_NE(nullptr, cache_response);

  histograms.ExpectUniqueSample("SafeBrowsing.RT.ThreatInfoSize",
                                /* sample */ 1,
                                /* expected_count */ 1);
  histograms.ExpectTotalCount("SafeBrowsing.RT.Response.LlamaTriggerRuleId", 2);
  histograms.ExpectBucketCount("SafeBrowsing.RT.Response.LlamaTriggerRuleId",
                               12, 1);
  histograms.ExpectBucketCount("SafeBrowsing.RT.Response.LlamaTriggerRuleId",
                               13, 1);
  histograms.ExpectUniqueSample("SafeBrowsing.RT.HasAccessTokenFromFetcher",
                                /*sample=*/true, /*expected_bucket_count=*/1);
  histograms.ExpectUniqueSample(
      "SafeBrowsing.RT.HasAccessTokenFromFetcher.Consumer", /*sample=*/true,
      /*expected_bucket_count=*/1);
  histograms.ExpectTotalCount("SafeBrowsing.RT.GetToken.TimeTaken",
                              /*expected_count=*/1);
  histograms.ExpectTotalCount("SafeBrowsing.RT.GetToken.TimeTaken.Consumer",
                              /*expected_count=*/1);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestStartLookup_NoTokenWhenTokenIsUnavailable) {
  base::HistogramTester histograms;
  EnableRealTimeUrlLookup({}, {});
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH,
                        /*client_side_detection_type=*/std::nullopt,
                        /*llama_trigger_rule_ids=*/{13});

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_FALSE(request_proto.has_dm_token());
        EXPECT_FALSE(request_proto.has_email());
        EXPECT_FALSE(request_proto.has_content_area_account_email());
        EXPECT_FALSE(request_proto.has_browser_dm_token());
        EXPECT_FALSE(request_proto.has_profile_dm_token());
        EXPECT_FALSE(request_proto.has_client_reporting_metadata());
        EXPECT_TRUE(request_proto.local_ips().empty());

        EXPECT_FALSE(
            request.headers.HasHeader(net::HttpRequestHeaders::kAuthorization));
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  EXPECT_TRUE(raw_token_fetcher()->WasStartCalled());
  // Token fetcher returns empty string when the token is unavailable.
  FulfillAccessTokenRequest("");
  response_callback.Wait();

  histograms.ExpectUniqueSample("SafeBrowsing.RT.HasTokenInRequest",
                                /* sample */ 0,
                                /* expected_count */ 1);
  // Not logged because `client_side_detection_type` is not `FORCE_REQUEST`.
  histograms.ExpectTotalCount("SafeBrowsing.RT.Response.LlamaTriggerRuleId", 0);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestStartLookup_NoTokenWhenNotConfiguredInClient) {
  EnableMbb();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        // Cookies should be attached when token is empty.
        EXPECT_EQ(request.credentials_mode,
                  network::mojom::CredentialsMode::kInclude);

        EXPECT_FALSE(
            request.headers.HasHeader(net::HttpRequestHeaders::kAuthorization));
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();

  // Check the response is cached.
  std::unique_ptr<RTLookupResponse> cache_response =
      GetCachedRealTimeUrlVerdict(url);
  EXPECT_NE(nullptr, cache_response);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestStartLookup_OnInvalidAccessTokenCalledResponseCodeUnauthorized) {
  EnableMbb();
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);
  SetUpFailureResponse(net::HTTP_UNAUTHORIZED);

  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  WaitableMockRTLookupResponseCallback response_callback;
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(1);
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                     /* is_cached_response */ false, _));

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  FulfillAccessTokenRequest("invalid_token_string");
  EXPECT_CALL(*raw_token_fetcher(),
              OnInvalidAccessToken("invalid_token_string"))
      .Times(1);
  response_callback.Wait();
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestStartLookup_OnInvalidAccessTokenNotCalledResponseCodeForbidden) {
  EnableMbb();
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);
  SetUpFailureResponse(net::HTTP_FORBIDDEN);

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                     /* is_cached_response */ false, _));

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  FulfillAccessTokenRequest("invalid_token_string");
  EXPECT_CALL(*raw_token_fetcher(), OnInvalidAccessToken(_)).Times(0);
  response_callback.Wait();
}

TEST_F(RealTimeUrlLookupServiceTest, TestReferrerChain_ReferrerChainAttached) {
  EnableMbb();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  ReferrerChain returned_referrer_chain;
  double navigation_time_msec =
      base::Time::Now().InMillisecondsSinceUnixEpoch();
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestUrl, /*main_frame_url=*/"",
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               navigation_time_msec)
          .get());
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestReferrerUrl, /*main_frame_url=*/"",
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               navigation_time_msec)
          .get());
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(
                  url, /*user_gesture_count_limit=*/2, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByEventURL(
                  url, _, /*user_gesture_count_limit=*/2, _))
      .Times(0);

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));
  bool request_validated;
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));

        EXPECT_EQ(4, request_proto.version());
        // Check referrer chain is attached.
        EXPECT_EQ(2, request_proto.referrer_chain().size());
        EXPECT_EQ(kTestUrl, request_proto.referrer_chain().Get(0).url());
        EXPECT_EQ(kTestReferrerUrl,
                  request_proto.referrer_chain().Get(1).url());
        request_validated = true;
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
  EXPECT_TRUE(request_validated);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestReferrerChain_SanitizedIfSubresourceNotAllowed) {
  EnableMbb();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  ReferrerChain returned_referrer_chain;
  double navigation_time_msec =
      base::Time::Now().InMillisecondsSinceUnixEpoch();
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeUrl, kTestUrl,
                               kTestSubframeReferrerUrl, kTestReferrerUrl,
                               navigation_time_msec)
          .get());
  returned_referrer_chain.Mutable(0)->add_ip_addresses("1.2.3.4");
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestReferrerUrl, /*main_frame_url=*/"",
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               navigation_time_msec)
          .get());
  returned_referrer_chain.Mutable(1)->add_ip_addresses("5.6.7.8");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(
                  url, /*user_gesture_count_limit=*/2, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByEventURL(
                  url, _, /*user_gesture_count_limit=*/2, _))
      .Times(0);

  bool request_validated;
  WaitableMockRTLookupResponseCallback response_callback;
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));

        EXPECT_EQ(4, request_proto.version());
        EXPECT_EQ(2, request_proto.referrer_chain().size());
        // The first entry is sanitized because it is triggered in a
        // subframe.
        EXPECT_EQ(kTestUrl, request_proto.referrer_chain().Get(0).url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(0).has_main_frame_url());
        EXPECT_TRUE(
            request_proto.referrer_chain().Get(0).is_subframe_url_removed());
        EXPECT_EQ(kTestReferrerUrl,
                  request_proto.referrer_chain().Get(0).referrer_url());
        EXPECT_FALSE(request_proto.referrer_chain()
                         .Get(0)
                         .has_referrer_main_frame_url());
        EXPECT_TRUE(request_proto.referrer_chain()
                        .Get(0)
                        .is_subframe_referrer_url_removed());
        // The second entry is not sanitized because it is triggered in a
        // mainframe.
        EXPECT_EQ(kTestReferrerUrl,
                  request_proto.referrer_chain().Get(1).url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(1).is_subframe_url_removed());
        EXPECT_FALSE(request_proto.referrer_chain()
                         .Get(1)
                         .is_subframe_referrer_url_removed());
        // Server IP addresses are stripped for MBB-only users.
        EXPECT_EQ(0, request_proto.referrer_chain().Get(0).ip_addresses_size());
        EXPECT_EQ(0, request_proto.referrer_chain().Get(1).ip_addresses_size());

        request_validated = true;
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
  EXPECT_TRUE(request_validated);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestReferrerChain_NotSanitizedIfSubresourceAllowed) {
  EnableMbb();
  // Subresource is allowed when enhanced protection is enabled.
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  ReferrerChain returned_referrer_chain;
  double navigation_time_msec =
      base::Time::Now().InMillisecondsSinceUnixEpoch();
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeUrl, kTestUrl,
                               kTestSubframeReferrerUrl, kTestReferrerUrl,
                               navigation_time_msec)
          .get());
  returned_referrer_chain.Mutable(0)->add_ip_addresses("1.2.3.4");
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeReferrerUrl, kTestReferrerUrl,
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               navigation_time_msec)
          .get());
  returned_referrer_chain.Mutable(1)->add_ip_addresses("5.6.7.8");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(
                  url, /*user_gesture_count_limit=*/2, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByEventURL(
                  url, _, /*user_gesture_count_limit=*/2, _))
      .Times(0);

  bool request_validated;
  WaitableMockRTLookupResponseCallback response_callback;
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_EQ(4, request_proto.version());
        EXPECT_EQ(2, request_proto.referrer_chain().size());
        // Check referrer chain is not sanitized.
        EXPECT_EQ(kTestSubframeUrl,
                  request_proto.referrer_chain().Get(0).url());
        EXPECT_EQ(kTestUrl,
                  request_proto.referrer_chain().Get(0).main_frame_url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(0).is_subframe_url_removed());
        EXPECT_EQ(kTestSubframeReferrerUrl,
                  request_proto.referrer_chain().Get(0).referrer_url());
        EXPECT_EQ(
            kTestReferrerUrl,
            request_proto.referrer_chain().Get(0).referrer_main_frame_url());
        EXPECT_FALSE(request_proto.referrer_chain()
                         .Get(0)
                         .is_subframe_referrer_url_removed());
        EXPECT_EQ(kTestSubframeReferrerUrl,
                  request_proto.referrer_chain().Get(1).url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(1).is_subframe_url_removed());
        EXPECT_THAT(request_proto.referrer_chain().Get(0).ip_addresses(),
                    testing::ElementsAre("1.2.3.4"));
        EXPECT_THAT(request_proto.referrer_chain().Get(1).ip_addresses(),
                    testing::ElementsAre("5.6.7.8"));

        request_validated = true;
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
  EXPECT_TRUE(request_validated);
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestReferrerChain_SanitizedIfMinAllowedTimestampIsMaxTime) {
  // Test edge case of max time set for referrer chains timestamp.
  SetMinAllowedTimestampForReferrerChains(base::Time::Max());
  EnableRealTimeUrlLookup({kSafeBrowsingWaitForDnsForRealTimeLookup}, {});
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  ReferrerChain returned_referrer_chain;
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeUrl, kTestUrl,
                               kTestSubframeReferrerUrl, kTestReferrerUrl,
                               base::Time::Now().InMillisecondsSinceUnixEpoch())
          .get());
  returned_referrer_chain.Mutable(0)->add_ip_addresses("1.2.3.4");
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeReferrerUrl, kTestReferrerUrl,
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               base::Time::Now().InMillisecondsSinceUnixEpoch())
          .get());
  returned_referrer_chain.Mutable(1)->add_ip_addresses("5.6.7.8");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(
                  url, /*user_gesture_count_limit=*/2, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByEventURL(
                  url, _, /*user_gesture_count_limit=*/2, _))
      .Times(0);

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  bool request_validated;
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));

        EXPECT_EQ(4, request_proto.version());
        EXPECT_EQ(2, request_proto.referrer_chain().size());
        // The first referrer chain is sanitized.
        EXPECT_EQ("", request_proto.referrer_chain().Get(0).url());
        EXPECT_EQ("", request_proto.referrer_chain().Get(0).main_frame_url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(0).is_subframe_url_removed());
        EXPECT_EQ("", request_proto.referrer_chain().Get(0).referrer_url());
        EXPECT_EQ(
            "",
            request_proto.referrer_chain().Get(0).referrer_main_frame_url());
        EXPECT_FALSE(request_proto.referrer_chain()
                         .Get(0)
                         .is_subframe_referrer_url_removed());
        EXPECT_TRUE(
            request_proto.referrer_chain().Get(0).is_url_removed_by_policy());
        EXPECT_EQ(0, request_proto.referrer_chain().Get(0).ip_addresses_size());

        // The second referrer chain is sanitized too.
        EXPECT_EQ("", request_proto.referrer_chain().Get(1).url());
        EXPECT_EQ("", request_proto.referrer_chain().Get(1).main_frame_url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(1).is_subframe_url_removed());
        EXPECT_EQ("", request_proto.referrer_chain().Get(1).referrer_url());
        EXPECT_EQ(
            "",
            request_proto.referrer_chain().Get(1).referrer_main_frame_url());
        EXPECT_FALSE(request_proto.referrer_chain()
                         .Get(1)
                         .is_subframe_referrer_url_removed());
        EXPECT_TRUE(
            request_proto.referrer_chain().Get(1).is_url_removed_by_policy());
        EXPECT_EQ(0, request_proto.referrer_chain().Get(1).ip_addresses_size());

        request_validated = true;
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
  EXPECT_TRUE(request_validated);
  EXPECT_EQ(0, mock_network_context_.resolve_host_called_count());
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestReferrerChain_SanitizedIfMinAllowedTimestampIsNotMet) {
  // Set the first referrer chain before real time URL lookup is enabled.
  // Note that this set up is different from the real referrer chain which
  // is stored in reverse chronological order, but it doesn't affect this
  // test.
  ReferrerChain returned_referrer_chain;
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeUrl, kTestUrl,
                               kTestSubframeReferrerUrl, kTestReferrerUrl,
                               base::Time::Now().InMillisecondsSinceUnixEpoch())
          .get());

  task_environment_.FastForwardBy(base::Minutes(1));
  SetMinAllowedTimestampForReferrerChains(base::Time::Now());
  EnableMbb();
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestSubframeReferrerUrl, kTestReferrerUrl,
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               base::Time::Now().InMillisecondsSinceUnixEpoch())
          .get());
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(
                  url, /*user_gesture_count_limit=*/2, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByEventURL(
                  url, _, /*user_gesture_count_limit=*/2, _))
      .Times(0);

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  bool request_validated;
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));

        EXPECT_EQ(4, request_proto.version());
        EXPECT_EQ(2, request_proto.referrer_chain().size());
        // Check the first referrer chain is sanitized because it's logged
        // before real time URL lookup is enabled.
        EXPECT_EQ("", request_proto.referrer_chain().Get(0).url());
        EXPECT_EQ("", request_proto.referrer_chain().Get(0).main_frame_url());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(0).is_subframe_url_removed());
        EXPECT_EQ("", request_proto.referrer_chain().Get(0).referrer_url());
        EXPECT_EQ(
            "",
            request_proto.referrer_chain().Get(0).referrer_main_frame_url());
        EXPECT_FALSE(request_proto.referrer_chain()
                         .Get(0)
                         .is_subframe_referrer_url_removed());
        EXPECT_TRUE(
            request_proto.referrer_chain().Get(0).is_url_removed_by_policy());

        // The second referrer chain should be sanitized based on the user
        // consent.
        EXPECT_EQ(kTestReferrerUrl,
                  request_proto.referrer_chain().Get(1).url());
        EXPECT_TRUE(
            request_proto.referrer_chain().Get(1).is_subframe_url_removed());
        EXPECT_FALSE(
            request_proto.referrer_chain().Get(1).is_url_removed_by_policy());

        request_validated = true;
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
  EXPECT_TRUE(request_validated);
}

// Tests that when a call to IdentifyReferrerChainByPendingEventURL does not
// identify the referrer chain, the service falls back to
// IdentifyReferrerChainByEventURL.
TEST_F(RealTimeUrlLookupServiceTest,
       TestReferrerChain_FallbackToEventUrlReferrerChain) {
  base::HistogramTester histogram_tester;
  EnableRealTimeUrlLookup({}, {});
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  ReferrerChain returned_referrer_chain;
  double navigation_time_msec =
      base::Time::Now().InMillisecondsSinceUnixEpoch();
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestUrl, /*main_frame_url=*/"",
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               navigation_time_msec)
          .get());
  returned_referrer_chain.Add()->Swap(
      CreateReferrerChainEntry(kTestReferrerUrl, /*main_frame_url=*/"",
                               /*referrer_url=*/"",
                               /*referrer_main_frame_url=*/"",
                               navigation_time_msec)
          .get());
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(
                  url, /*user_gesture_count_limit=*/2, _))
      .WillOnce(Return(ReferrerChainProvider::NAVIGATION_EVENT_NOT_FOUND));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByEventURL(
                  url, _, /*user_gesture_count_limit=*/2, _))
      .WillOnce(DoAll(SetArgPointee<3>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));
  bool request_validated;
  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        // Check referrer chain is attached.
        EXPECT_EQ(2, request_proto.referrer_chain().size());
        EXPECT_EQ(kTestUrl, request_proto.referrer_chain().Get(0).url());
        EXPECT_EQ(kTestReferrerUrl,
                  request_proto.referrer_chain().Get(1).url());
        request_validated = true;
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);
  response_callback.Wait();
  EXPECT_TRUE(request_validated);
}

TEST_F(RealTimeUrlLookupServiceTest, TestShutdown_CallbackNotPostedOnShutdown) {
  EnableMbb();
  GURL url(kTestUrl);

  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(1);

  base::MockCallback<RTLookupResponseCallback> response_callback;

  EXPECT_CALL(response_callback, Run(_, _, _)).Times(0);

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  rt_service()->Shutdown();

  task_environment_.RunUntilIdle();
}

TEST_F(RealTimeUrlLookupServiceTest, TestShutdown_CacheManagerReset) {
  // Shutdown and delete depending objects.
  rt_service()->Shutdown();
  cache_manager_.reset();
  content_setting_map_->ShutdownOnUIThread();
  content_setting_map_.reset();

  // Post a task to cache_manager_ to cache the verdict.
  MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::DANGEROUS,
      RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
      "a.example.test/path1/path2",
      RTLookupResponse::ThreatInfo::COVERING_MATCH);

  // The task to cache_manager_ should be cancelled and not cause crash.
  task_environment_.RunUntilIdle();
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestShutdown_SendRequestNotCalledOnShutdown) {
  // Never send the request if shutdown is triggered before OnGetAccessToken().
  EnableMbb();
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);

  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  testing::StrictMock<base::MockCallback<RTLookupResponseCallback>>
      response_callback;

  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(0);
  EXPECT_CALL(response_callback, Run(_, _, _)).Times(0);

  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  rt_service()->Shutdown();

  task_environment_.RunUntilIdle();
}

TEST_F(RealTimeUrlLookupServiceTest, TestSendSampledRequest) {
  EnableMbb();
  // Enabling access token does not affect sending sampled ping.
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);

  MustRunInterceptor interceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));

        EXPECT_EQ(4, request_proto.version());
        EXPECT_EQ(2, request_proto.report_type());
        EXPECT_EQ(1, request_proto.frame_type());
      }));
  test_url_loader_factory_.SetInterceptor(interceptor.GetCallback());

  rt_service()->SendSampledRequest(
      url, base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);
  rt_service()->Shutdown();

  task_environment_.RunUntilIdle();
}

TEST_F(RealTimeUrlLookupServiceTest, TestConcurrentSendSampledRequests) {
  EnableMbb();
  // Enabling access token does not affect sending sampled ping.
  EnableTokenFetchesInClient();
  GURL url(kTestUrl);

  // Only one network request should be made.
  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(1);

  // Send two sampled requests.
  rt_service()->SendSampledRequest(
      url, base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);
  rt_service()->SendSampledRequest(
      url, base::SequencedTaskRunner::GetCurrentDefault(),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);
  rt_service()->Shutdown();

  task_environment_.RunUntilIdle();
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestCanSendRTSampleRequest_FeatureEnabled) {
  feature_list_.InitAndEnableFeature(
      safe_browsing::kExtendedReportingRemovePrefDependency);
  // When SBER is deprecated, sample requests are only sent when ESB is
  // enabled.
  EXPECT_FALSE(CanSendRTSampleRequest());
  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  rt_service()->set_bypass_probability_for_tests(true);
  EXPECT_TRUE(CanSendRTSampleRequest());
}

TEST_F(RealTimeUrlLookupServiceTest,
       TestCanSendRTSampleRequest_WithoutSBERDeprecation) {
  // When extended reporting is not enabled,
  // sample request will not be sent.
  EXPECT_FALSE(CanSendRTSampleRequest());
  // Enable extended reporting.
  EnableExtendedReporting();
  rt_service()->set_bypass_probability_for_tests(true);
  EXPECT_TRUE(CanSendRTSampleRequest());
}

TEST_F(RealTimeUrlLookupServiceTest, TestBackoffModeSet) {
  EnableMbb();
  auto perform_lookup = [this](bool make_fail) {
    GURL url(kTestUrl);
    SetUpFailureResponse(make_fail ? net::HTTP_INTERNAL_SERVER_ERROR
                                   : net::HTTP_OK);
    base::MockCallback<network::TestURLLoaderFactory::Interceptor>
        request_callback;
    test_url_loader_factory_.SetInterceptor(request_callback.Get());
    EXPECT_CALL(request_callback, Run(_)).Times(1);
    WaitableMockRTLookupResponseCallback response_callback;
    EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ !make_fail,
                                       /* is_cached_response */ false, _));
    rt_service()->StartLookup(url, response_callback.Get(),
                              base::SequencedTaskRunner::GetCurrentDefault(),
                              SessionID::InvalidValue(),
                              /*referring_app_info=*/std::nullopt);
    response_callback.Wait();
  };
  auto perform_failing_lookup = [perform_lookup]() { perform_lookup(true); };
  auto perform_successful_lookup = [perform_lookup]() {
    perform_lookup(false);
  };

  // Failing lookups 1 and 2 don't trigger backoff mode. Lookup 3 does.
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup();
  EXPECT_TRUE(IsInBackoffMode());

  // Backoff mode should still be set until 5 minutes later.
  task_environment_.FastForwardBy(base::Seconds(299));
  EXPECT_TRUE(IsInBackoffMode());
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(IsInBackoffMode());

  // Backoff mode only occurs after 3 *consecutive* failures.
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_successful_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
}

TEST_F(RealTimeUrlLookupServiceTest, TestBackoffModeSet_UnparseableResponse) {
  EnableMbb();
  auto perform_failing_lookup = [this]() {
    GURL url(kTestUrl);
    test_url_loader_factory_.AddResponse(kRealTimeLookupUrlPrefix,
                                         "unparseable-response");
    base::MockCallback<network::TestURLLoaderFactory::Interceptor>
        request_callback;
    test_url_loader_factory_.SetInterceptor(request_callback.Get());
    EXPECT_CALL(request_callback, Run(_)).Times(1);

    WaitableMockRTLookupResponseCallback response_callback;
    EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                       /* is_cached_response */ false, _));
    rt_service()->StartLookup(url, response_callback.Get(),
                              base::SequencedTaskRunner::GetCurrentDefault(),
                              SessionID::InvalidValue(),
                              /*referring_app_info=*/std::nullopt);
    response_callback.Wait();
  };

  perform_failing_lookup();
  perform_failing_lookup();
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup();
  EXPECT_TRUE(IsInBackoffMode());
}

TEST_F(RealTimeUrlLookupServiceTest, TestBackoffModeRespected_Cached) {
  EnableMbb();

  // Cache a response for |cached_url|.
  GURL cached_url = GURL("https://example.cached.url");
  MayBeCacheRealTimeUrlVerdictSync(
      RTLookupResponse::ThreatInfo::DANGEROUS,
      RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
      "example.cached.url/", RTLookupResponse::ThreatInfo::COVERING_MATCH);

  // Enable backoff mode by running 3 failing requests.
  GURL url(kTestUrl);
  RunSimpleFailingRequest(url);
  RunSimpleFailingRequest(url);
  RunSimpleFailingRequest(url);
  EXPECT_TRUE(IsInBackoffMode());

  // Run a request for the original |cached_url|. In spite of being in backoff
  // mode, the cached response should apply before the lookup decides to quit
  // due to backoff.
  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(request_callback, Run(_)).Times(0);
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ true, _));
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  rt_service()->StartLookup(cached_url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
}

TEST_F(RealTimeUrlLookupServiceTest, TestBackoffModeRespected_NotCached) {
  EnableMbb();

  // Enable backoff mode by running 3 failing requests.
  GURL url(kTestUrl);
  RunSimpleFailingRequest(url);
  RunSimpleFailingRequest(url);
  RunSimpleFailingRequest(url);
  EXPECT_TRUE(IsInBackoffMode());

  // Since the response is not already cached, the lookup will fail since the
  // service is in backoff mode.
  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(request_callback, Run(_)).Times(0);
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                     /* is_cached_response */ false, _));
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  rt_service()->StartLookup(url, response_callback.Get(),
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            SessionID::InvalidValue(),
                            /*referring_app_info=*/std::nullopt);

  response_callback.Wait();
}

TEST_F(RealTimeUrlLookupServiceTest, TestRetriableErrors) {
  EnableMbb();
  auto perform_failing_lookup = [this](net::Error net_error) {
    CHECK_NE(net_error, net::OK);
    GURL url(kTestUrl);
    SetUpFailureResponse(net::HTTP_OK, net_error);
    base::MockCallback<network::TestURLLoaderFactory::Interceptor>
        request_callback;
    test_url_loader_factory_.SetInterceptor(request_callback.Get());
    EXPECT_CALL(request_callback, Run(_)).Times(1);

    WaitableMockRTLookupResponseCallback response_callback;
    EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                       /* is_cached_response */ false, _));
    rt_service()->StartLookup(url, response_callback.Get(),
                              base::SequencedTaskRunner::GetCurrentDefault(),
                              SessionID::InvalidValue(),
                              /*referring_app_info=*/std::nullopt);
    response_callback.Wait();
  };

  // Retriable errors should not trigger backoff mode.
  perform_failing_lookup(net::ERR_INTERNET_DISCONNECTED);
  perform_failing_lookup(net::ERR_NETWORK_CHANGED);
  perform_failing_lookup(net::ERR_INTERNET_DISCONNECTED);
  perform_failing_lookup(net::ERR_NETWORK_CHANGED);
  perform_failing_lookup(net::ERR_INTERNET_DISCONNECTED);
  perform_failing_lookup(net::ERR_NETWORK_CHANGED);
  EXPECT_FALSE(IsInBackoffMode());

  // Retriable errors should not reset the backoff counter back to 0.
  perform_failing_lookup(net::ERR_FAILED);
  perform_failing_lookup(net::ERR_FAILED);
  perform_failing_lookup(net::ERR_INTERNET_DISCONNECTED);
  EXPECT_FALSE(IsInBackoffMode());
  perform_failing_lookup(net::ERR_FAILED);
  EXPECT_TRUE(IsInBackoffMode());
}

TEST_F(RealTimeUrlLookupServiceTest, TestVerdictCacheBypass) {
  // Cache url response
  EnableRealTimeUrlLookup({}, {});
  GURL url(kTestUrl);
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);

  // Exactly one network request should be made.
  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(1);

  WaitableMockRTLookupResponseCallback response_callback;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));
  rt_service()->StartMaybeCachedLookup(
      GURL(kTestUrl), response_callback.Get(),
      base::SequencedTaskRunner::GetCurrentDefault(), SessionID::InvalidValue(),
      std::nullopt, false);
  response_callback.Wait();
}

}  // namespace safe_browsing
