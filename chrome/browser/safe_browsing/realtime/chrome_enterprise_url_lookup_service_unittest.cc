// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/realtime/chrome_enterprise_url_lookup_service.h"

#include <optional>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/safe_browsing/chrome_user_population_helper.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/enterprise/common/proto/synced/browser_events.pb.h"
#include "components/enterprise/connectors/core/connectors_prefs.h"
#include "components/google/core/common/search_host_override.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/policy_types.h"
#include "components/safe_browsing/core/browser/referrer_chain_provider.h"
#include "components/safe_browsing/core/browser/referring_app_info/referring_app_info.h"
#include "components/safe_browsing/core/browser/safe_browsing_token_fetcher.h"
#include "components/safe_browsing/core/browser/sync/sync_utils.h"
#include "components/safe_browsing/core/browser/test_safe_browsing_token_fetcher.h"
#include "components/safe_browsing/core/browser/verdict_cache_manager.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/platform_test.h"

using base::test::RunOnceClosure;
using ::testing::_;
using testing::DoAll;
using testing::Return;
using testing::SetArgPointee;

namespace safe_browsing {

namespace {
constexpr char kRealTimeLookupUrl[] =
    "https://enterprise-safebrowsing.googleapis.com/safebrowsing/clientreport/"
    "realtime";

constexpr char kRealTimeLookupNewUrl[] =
    "https://safebrowsing.google.com/enterprise/url/report";

constexpr char kTestProfileEmail[] = "test@example.com";
constexpr char kContentAreaAccountEmail[] = "area@example.com";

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

}  // namespace

class ChromeEnterpriseRealTimeUrlLookupServiceTest : public PlatformTest {
 public:
  void SetUp() override {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    EXPECT_TRUE(profile_manager_->SetUp());
    HostContentSettingsMap::RegisterProfilePrefs(test_pref_service_.registry());
    safe_browsing::RegisterProfilePrefs(test_pref_service_.registry());
    enterprise_connectors::RegisterProfilePrefs(test_pref_service_.registry());
    PlatformTest::SetUp();

    test_shared_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);

    content_setting_map_ = new HostContentSettingsMap(
        &test_pref_service_, false /* is_off_the_record */,
        false /* store_last_modified */, false /* restore_session */,
        false /*should_record_metrics*/);
    cache_manager_ = std::make_unique<VerdictCacheManager>(
        /*history_service=*/nullptr, content_setting_map_.get(),
        &test_pref_service_,
        /*sync_observer=*/nullptr);
    referrer_chain_provider_ = std::make_unique<MockReferrerChainProvider>();

    test_profile_ = profile_manager_->CreateTestingProfile("testing_profile");

    identity_test_env_.MakePrimaryAccountAvailable(
        kTestProfileEmail, signin::ConsentLevel::kSignin);

    management_service_ = std::make_unique<policy::ManagementService>(
        std::vector<std::unique_ptr<policy::ManagementStatusProvider>>());

    enterprise_rt_service_ =
        CreateServiceAndEnablePolicy(test_profile_, /*is_off_the_record=*/false,
                                     /*is_guest_session=*/false,
                                     /*is_isolated_profile=*/false,
                                     /*set_raw_token_fetcher=*/true);
  }

  void TearDown() override {
    cache_manager_.reset();
    content_setting_map_->ShutdownOnUIThread();
  }

  std::unique_ptr<ChromeEnterpriseRealTimeUrlLookupService>
  CreateServiceAndEnablePolicy(Profile* profile,
                               bool is_off_the_record = false,
                               bool is_guest_session = false,
                               bool is_isolated_profile = false,
                               bool set_raw_token_fetcher = false) {
    auto token_fetcher = std::make_unique<TestSafeBrowsingTokenFetcher>();
    if (set_raw_token_fetcher) {
      raw_token_fetcher_ = token_fetcher.get();
    }

    auto enterprise_rt_service = std::make_unique<
        ChromeEnterpriseRealTimeUrlLookupService>(
        test_shared_loader_factory_, cache_manager_.get(),
        base::BindRepeating(
            [](Profile* profile, syncer::TestSyncService* test_sync_service) {
              ChromeUserPopulation population =
                  GetUserPopulationForProfile(profile);
              population.set_is_history_sync_enabled(
                  safe_browsing::SyncUtils::IsHistorySyncEnabled(
                      test_sync_service));
              population.set_profile_management_status(
                  ChromeUserPopulation::NOT_MANAGED);
              population.set_is_under_advanced_protection(true);
              return population;
            },
            profile, &test_sync_service_),
        std::move(token_fetcher),
        // TODO(crbug.com/406211981): Replace with mock ConnectorsServiceBase.
        enterprise_connectors::ConnectorsServiceFactory::GetForBrowserContext(
            profile),
        referrer_chain_provider_.get(), &test_pref_service_,
        /*webui_delegate=*/nullptr, identity_test_env_.identity_manager(),
        management_service_.get(), is_off_the_record, is_guest_session,
        is_isolated_profile,
        base::BindRepeating([]() -> std::string { return kTestProfileEmail; }),
        base::BindRepeating([](const GURL& tab_url) -> std::string {
          return kContentAreaAccountEmail;
        }),
        base::BindRepeating([] { return true; }),
        /*is_command_line_switch_supported=*/true,
        /*intelligent_scan_delegate=*/nullptr,
        /*network_context_getter=*/base::NullCallback(),
        base::BindRepeating(
            [](ChromeEnterpriseRealTimeUrlLookupServiceTest* test,
               SessionID tab_id) {
              test->event_initiator_tab_ids_.push_back(tab_id);
              return test->event_initiator_;
            },
            base::Unretained(this)));

    test_pref_service_.SetInteger(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
        enterprise_connectors::REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
    test_pref_service_.SetInteger(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckScope,
        policy::POLICY_SCOPE_MACHINE);
    // ConnectorsService reads from the profile prefs until the dependency on
    // Profile is removed.
    profile->GetPrefs()->SetInteger(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
        enterprise_connectors::REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
    profile->GetPrefs()->SetInteger(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckScope,
        policy::POLICY_SCOPE_MACHINE);

    return enterprise_rt_service;
  }

  std::unique_ptr<RTLookupResponse> GetCachedRealTimeUrlVerdict(
      const GURL& url) {
    return enterprise_rt_service_->GetCachedRealTimeUrlVerdict(url);
  }

  ChromeEnterpriseRealTimeUrlLookupService* enterprise_rt_service() {
    return enterprise_rt_service_.get();
  }

  GURL GetRealTimeLookupUrl() {
    return enterprise_rt_service_->GetRealTimeLookupUrl();
  }

  bool CanPerformFullURLLookupWithToken(
      ChromeEnterpriseRealTimeUrlLookupService* service) {
    return service->CanPerformFullURLLookupWithToken();
  }

  void FulfillAccessTokenRequest(std::string token) {
    raw_token_fetcher_->RunAccessTokenCallback(token);
  }

  TestSafeBrowsingTokenFetcher* raw_token_fetcher() {
    return raw_token_fetcher_;
  }

  void MayBeCacheRealTimeUrlVerdict(
      RTLookupResponse::ThreatInfo::VerdictType verdict_type,
      RTLookupResponse::ThreatInfo::ThreatType threat_type,
      int cache_duration_sec,
      const std::string& cache_expression,
      RTLookupResponse::ThreatInfo::CacheExpressionMatchType
          cache_expression_match_type) {
    RTLookupResponse response;
    RTLookupResponse::ThreatInfo* new_threat_info = response.add_threat_info();
    new_threat_info->set_verdict_type(verdict_type);
    new_threat_info->set_threat_type(threat_type);
    new_threat_info->set_cache_duration_sec(cache_duration_sec);
    new_threat_info->set_cache_expression_using_match_type(cache_expression);
    new_threat_info->set_cache_expression_match_type(
        cache_expression_match_type);
    enterprise_rt_service_->MayBeCacheRealTimeUrlVerdict(response);
  }

  void SetUpRTLookupResponse(
      RTLookupResponse::ThreatInfo::VerdictType verdict_type,
      RTLookupResponse::ThreatInfo::ThreatType threat_type,
      int cache_duration_sec,
      const std::string& cache_expression,
      RTLookupResponse::ThreatInfo::CacheExpressionMatchType
          cache_expression_match_type) {
    RTLookupResponse response;
    RTLookupResponse::ThreatInfo* new_threat_info = response.add_threat_info();
    RTLookupResponse::ThreatInfo threat_info;
    threat_info.set_verdict_type(verdict_type);
    threat_info.set_threat_type(threat_type);
    threat_info.set_cache_duration_sec(cache_duration_sec);
    threat_info.set_cache_expression_using_match_type(cache_expression);
    threat_info.set_cache_expression_match_type(cache_expression_match_type);
    *new_threat_info = threat_info;
    std::string expected_response_str;
    response.SerializeToString(&expected_response_str);
    test_url_loader_factory_.AddResponse(
        base::FeatureList::IsEnabled(kEnterpriseRealTimeUrlCheckNewUrl)
            ? kRealTimeLookupNewUrl
            : kRealTimeLookupUrl,
        expected_response_str);
  }

  // Must be the first member to be initialized first and destroyed last.
  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
  std::unique_ptr<policy::ManagementService> management_service_;
  signin::IdentityTestEnvironment identity_test_env_;
  // TestingProfileManager owns `test_profile_` so it must be freed after all
  // reference to the test profile are freed.
  std::unique_ptr<TestingProfileManager> profile_manager_;
  // Returned by the event initiator callback injected into
  // `enterprise_rt_service_`, and the tab IDs it was queried with. Declared
  // before the service so they outlive it.
  std::optional<chrome::cros::reporting::proto::EventInitiatorInfo>
      event_initiator_;
  std::vector<SessionID> event_initiator_tab_ids_;
  std::unique_ptr<ChromeEnterpriseRealTimeUrlLookupService>
      enterprise_rt_service_;
  std::unique_ptr<VerdictCacheManager> cache_manager_;
  scoped_refptr<HostContentSettingsMap> content_setting_map_;
  raw_ptr<TestSafeBrowsingTokenFetcher> raw_token_fetcher_ = nullptr;
  sync_preferences::TestingPrefServiceSyncable test_pref_service_;
  raw_ptr<TestingProfile> test_profile_;
  syncer::TestSyncService test_sync_service_;
  std::unique_ptr<MockReferrerChainProvider> referrer_chain_provider_;
};

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_ResponseIsAlreadyCached) {
  GURL url("http://example.test/");
  MayBeCacheRealTimeUrlVerdict(RTLookupResponse::ThreatInfo::DANGEROUS,
                               RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING,
                               60, "example.test/",
                               RTLookupResponse::ThreatInfo::COVERING_MATCH);
  task_environment_.RunUntilIdle();

  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(0);
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ true, _));

  task_environment_.RunUntilIdle();
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_RequestWithDmTokenAndAccessToken) {
  base::HistogramTester histogram_tester;
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  ReferrerChain returned_referrer_chain;
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));

  base::MockCallback<RTLookupResponseCallback> response_callback;
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ true,
                                     /* is_cached_response */ false, _));

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_EQ("http://example.test/", request_proto.url());
        EXPECT_EQ("dm_token", request_proto.dm_token());
        EXPECT_EQ("test@example.com", request_proto.email());
        EXPECT_EQ("dm_token", request_proto.browser_dm_token());
        EXPECT_TRUE(request_proto.has_client_reporting_metadata());
        EXPECT_EQ(kContentAreaAccountEmail,
                  request_proto.content_area_account_email());
        EXPECT_EQ("", request_proto.profile_dm_token());
        EXPECT_FALSE(request_proto.local_ips().empty());
        EXPECT_EQ(ChromeUserPopulation::SAFE_BROWSING,
                  request_proto.population().user_population());
        EXPECT_TRUE(request_proto.population().is_history_sync_enabled());
        EXPECT_EQ(ChromeUserPopulation::NOT_MANAGED,
                  request_proto.population().profile_management_status());
        EXPECT_TRUE(request_proto.population().is_under_advanced_protection());

        EXPECT_THAT(
            request.headers.GetHeader(net::HttpRequestHeaders::kAuthorization),
            testing::Optional(std::string("Bearer access_token_string")));

        request_validated = true;
      }));

  EXPECT_TRUE(raw_token_fetcher()->WasStartCalled());
  FulfillAccessTokenRequest("access_token_string");

  task_environment_.RunUntilIdle();

  EXPECT_TRUE(request_validated);

  // Check the response is cached.
  EXPECT_NE(nullptr, GetCachedRealTimeUrlVerdict(url));

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.RT.HasAccessTokenFromFetcher", /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.RT.HasAccessTokenFromFetcher.Enterprise", /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("SafeBrowsing.RT.GetToken.TimeTaken",
                                    /*expected_count=*/1);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.RT.GetToken.TimeTaken.Enterprise", /*expected_count=*/1);
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_OnInvalidAccessTokenCalledResponseCodeUnauthorized) {
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));

  test_url_loader_factory_.ClearResponses();
  auto head = network::CreateURLResponseHead(net::HTTP_UNAUTHORIZED);
  network::URLLoaderCompletionStatus status(net::OK);
  test_url_loader_factory_.AddResponse(
      GURL(base::FeatureList::IsEnabled(kEnterpriseRealTimeUrlCheckNewUrl)
               ? kRealTimeLookupNewUrl
               : kRealTimeLookupUrl),
      std::move(head), "", status);

  GURL url("http://example.test/");
  base::MockCallback<RTLookupResponseCallback> response_callback;
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  EXPECT_TRUE(raw_token_fetcher()->WasStartCalled());
  FulfillAccessTokenRequest("invalid_token_string");
  EXPECT_CALL(*raw_token_fetcher(),
              OnInvalidAccessToken("invalid_token_string"))
      .Times(1);

  base::RunLoop run_loop;
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                     /* is_cached_response */ false, _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  run_loop.Run();
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_EnhancedProtectionRequestWithReferringAppInfo) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  ReferrerChain returned_referrer_chain;
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));

  internal::ReferringAppInfo referring_app_info;
  referring_app_info.referring_app_name = "foo";
  referring_app_info.referring_webapk_start_url = GURL("https://webapp.test");
  referring_app_info.referring_webapk_manifest_id =
      GURL("https://webapp.test/id");

  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::ENHANCED_PROTECTION);
  base::MockCallback<RTLookupResponseCallback> response_callback;
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), referring_app_info);

  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _));

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_EQ("http://example.test/", request_proto.url());
        // ReferringAppInfo should be populated for ESB.
        EXPECT_TRUE(request_proto.has_referring_app_info());
        EXPECT_EQ(request_proto.referring_app_info().referring_app_name(),
                  "foo");
        // No WebAPK info for Enterprise RT lookup requests.
        EXPECT_FALSE(request_proto.referring_app_info().has_referring_webapk());
        request_validated = true;
      }));

  EXPECT_TRUE(raw_token_fetcher()->WasStartCalled());
  FulfillAccessTokenRequest("access_token_string");

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(request_validated);
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_StandardProtectionRequestWithNoReferringAppInfo) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::DANGEROUS,
                        RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING, 60,
                        "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  ReferrerChain returned_referrer_chain;
  ReferrerChainEntry* entry = returned_referrer_chain.Add();
  entry->set_url("http://example.test/");
  entry->add_ip_addresses("1.2.3.4");
  ReferrerChainEntry* cross_host_subframe = returned_referrer_chain.Add();
  cross_host_subframe->set_url("http://iframe.example.test/");
  cross_host_subframe->set_main_frame_url("http://example.test/");
  cross_host_subframe->add_ip_addresses("5.6.7.8");
  ReferrerChainEntry* same_host_subframe = returned_referrer_chain.Add();
  same_host_subframe->set_url("http://example.test/subframe");
  same_host_subframe->set_main_frame_url("http://example.test/");
  same_host_subframe->add_ip_addresses("9.10.11.12");
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(DoAll(SetArgPointee<2>(returned_referrer_chain),
                      Return(ReferrerChainProvider::SUCCESS)));

  internal::ReferringAppInfo referring_app_info;
  referring_app_info.referring_app_name = "foo";
  referring_app_info.referring_webapk_start_url = GURL("https://webapp.test");
  referring_app_info.referring_webapk_manifest_id =
      GURL("https://webapp.test/id");

  SetSafeBrowsingState(&test_pref_service_,
                       SafeBrowsingState::STANDARD_PROTECTION);
  base::MockCallback<RTLookupResponseCallback> response_callback;
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), referring_app_info);

  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _));

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_EQ("http://example.test/", request_proto.url());
        // ReferringAppInfo should not be populated for ESB.
        EXPECT_FALSE(request_proto.has_referring_app_info());
        // Enterprise lookups retain server IPs even under standard protection,
        // clearing them only when a cross-host subframe URL is replaced.
        ASSERT_EQ(3, request_proto.referrer_chain_size());
        EXPECT_THAT(request_proto.referrer_chain(0).ip_addresses(),
                    testing::ElementsAre("1.2.3.4"));
        EXPECT_EQ("http://example.test/",
                  request_proto.referrer_chain(1).url());
        EXPECT_TRUE(request_proto.referrer_chain(1).is_subframe_url_removed());
        EXPECT_THAT(request_proto.referrer_chain(1).ip_addresses(),
                    testing::IsEmpty());
        EXPECT_EQ("http://example.test/",
                  request_proto.referrer_chain(2).url());
        EXPECT_TRUE(request_proto.referrer_chain(2).is_subframe_url_removed());
        EXPECT_THAT(request_proto.referrer_chain(2).ip_addresses(),
                    testing::ElementsAre("9.10.11.12"));
        request_validated = true;
      }));

  EXPECT_TRUE(raw_token_fetcher()->WasStartCalled());
  FulfillAccessTokenRequest("access_token_string");

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(request_validated);
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_OffTheRecordDisabled) {
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  auto off_the_record_rt_service =
      CreateServiceAndEnablePolicy(test_profile_, /*is_off_the_record=*/true);
  ASSERT_FALSE(off_the_record_rt_service->CanPerformFullURLLookup());

  GURL url("http://example.test/");
  base::MockCallback<network::TestURLLoaderFactory::Interceptor>
      request_callback;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  off_the_record_rt_service->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  test_url_loader_factory_.SetInterceptor(request_callback.Get());
  EXPECT_CALL(request_callback, Run(_)).Times(0);
  EXPECT_CALL(response_callback, Run(/* is_rt_lookup_successful */ false,
                                     /* is_cached_response */ false, _));

  task_environment_.RunUntilIdle();
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestCanCheckSafeBrowsingHighConfidenceAllowlist_BypassAllowlistFeature) {
  test_profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, true);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));

  // Can check allowlist if `kEnterpriseRealTimeUrlCheckMode` is disabled.
  test_profile_->GetPrefs()->SetInteger(
      enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
      enterprise_connectors::REAL_TIME_CHECK_DISABLED);
  EXPECT_TRUE(
      enterprise_rt_service()->CanCheckSafeBrowsingHighConfidenceAllowlist());

  // Bypass allowlist if the `kEnterpriseRealTimeUrlCheckMode` pref is set.
  test_profile_->GetPrefs()->SetInteger(
      enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
      enterprise_connectors::REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
  EXPECT_FALSE(
      enterprise_rt_service()->CanCheckSafeBrowsingHighConfidenceAllowlist());
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest, CanPerformFullURLLookup) {
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  EXPECT_TRUE(enterprise_rt_service()->CanPerformFullURLLookup());
  EXPECT_TRUE(CanPerformFullURLLookupWithToken(enterprise_rt_service()));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       CanPerformFullURLLookup_GuestModeEnabled) {
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  auto guest_rt_service = CreateServiceAndEnablePolicy(
      test_profile_, /*is_off_the_record=*/false, /*is_guest_session=*/true);
  EXPECT_TRUE(guest_rt_service->CanPerformFullURLLookup());
  EXPECT_TRUE(CanPerformFullURLLookupWithToken(guest_rt_service.get()));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       CanPerformFullURLLookup_IsolatedModeEnabled) {
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  auto guest_rt_service = CreateServiceAndEnablePolicy(
      test_profile_, /*is_off_the_record=*/false, /*is_guest_session=*/false,
      /*is_isolated_profile=*/true);
  EXPECT_TRUE(guest_rt_service->CanPerformFullURLLookup());
  EXPECT_TRUE(CanPerformFullURLLookupWithToken(guest_rt_service.get()));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       CanPerformFullURLLookup_OffTheRecordDisabled) {
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  auto off_the_record_rt_service =
      CreateServiceAndEnablePolicy(test_profile_, /*is_off_the_record=*/true);
  EXPECT_FALSE(off_the_record_rt_service->CanPerformFullURLLookup());
  EXPECT_FALSE(
      CanPerformFullURLLookupWithToken(off_the_record_rt_service.get()));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       CheckShouldOverrideKnownSafeUrlDecision) {
  EXPECT_TRUE(enterprise_rt_service()->ShouldOverrideKnownSafeUrlDecision(
      GURL("chrome://flags/")));
  EXPECT_FALSE(enterprise_rt_service()->ShouldOverrideKnownSafeUrlDecision(
      GURL("chrome://newtab/")));
  EXPECT_FALSE(enterprise_rt_service()->ShouldOverrideKnownSafeUrlDecision(
      GURL("chrome://new-tab-page/")));
  EXPECT_FALSE(enterprise_rt_service()->ShouldOverrideKnownSafeUrlDecision(
      GURL("chrome://omnibox-popup.top-chrome/omnibox_popup_aim.html")));
  EXPECT_FALSE(enterprise_rt_service()->ShouldOverrideKnownSafeUrlDecision(
      GURL("chrome://omnibox-popup.top-chrome/")));
  EXPECT_FALSE(enterprise_rt_service()->ShouldOverrideKnownSafeUrlDecision(
      GURL("http://example.com/")));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest, CanCheckUrl) {
  // Standard URLs and private IP addresses are always checked.
  EXPECT_TRUE(
      enterprise_rt_service()->CanCheckUrl(GURL("https://google.com/")));
  EXPECT_TRUE(
      enterprise_rt_service()->CanCheckUrl(GURL("http://example.com/")));
  EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(GURL("http://192.168.1.1")));
  EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(GURL("http://172.16.2.2")));
  EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(GURL("http://127.0.0.1")));
  EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(GURL("about:srcdoc")));

  // chrome:// URLs delegate to ShouldOverrideKnownSafeUrlDecision.
  EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(GURL("chrome://flags/")));
  EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(GURL("chrome://newtab/")));
  EXPECT_FALSE(
      enterprise_rt_service()->CanCheckUrl(GURL("chrome://new-tab-page/")));
  EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(
      GURL("chrome://omnibox-popup.top-chrome/omnibox_popup_aim.html")));
  EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(
      GURL("chrome://omnibox-popup.top-chrome/")));

  // Non-chrome:// skiplist URLs when feature is disabled:
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        kEnterpriseRealTimeUrlCheckUrlSkiplist);
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(GURL("about:blank")));
    EXPECT_TRUE(
        enterprise_rt_service()->CanCheckUrl(GURL("chrome-native://newtab/")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://www.google.com/search/warmup.html")));
  }

  // Non-chrome:// skiplist URLs when feature is enabled:
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        kEnterpriseRealTimeUrlCheckUrlSkiplist);
    EXPECT_EQ(enterprise_rt_service()->CanCheckUrl(GURL("about:blank")),
              !BUILDFLAG(IS_ANDROID));
    EXPECT_FALSE(
        enterprise_rt_service()->CanCheckUrl(GURL("chrome-native://newtab/")));
    EXPECT_FALSE(
        enterprise_rt_service()->CanCheckUrl(GURL("chrome-native://newtab")));
    EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://www.google.com/search/warmup.html")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://alt.google.com/search/warmup.html")));
  }

  // The warmup page follows the Google search host override, without
  // activating the field trial for non-warmup paths or non-Google hosts.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kEnterpriseRealTimeUrlCheckUrlSkiplist, {}},
         {google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            "alt.google.com"}}}},
        {});
    EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(GURL()));
    EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://www.google.com/search/warmup.html")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://example.com/search/warmup.html")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://alt.google.com/search?q=warmup")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("http://alt.google.com/search/warmup.html")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://alt.google.com/search/warmup.html?a=b")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://alt.google.com:8443/search/warmup.html")));

    base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
        google_util::kGoogleSearchHostOverride);
    ASSERT_TRUE(trial);
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

    EXPECT_FALSE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://alt.google.com/search/warmup.html")));
    EXPECT_TRUE(enterprise_rt_service()->CanCheckUrl(
        GURL("https://other.google.com/search/warmup.html")));
  }
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestGetRealTimeLookupUrl_FeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEnterpriseRealTimeUrlCheckNewUrl);
  EXPECT_EQ(GURL(kRealTimeLookupNewUrl), GetRealTimeLookupUrl());
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_RequestCarriesExtensionInitiator) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::SAFE,
                        RTLookupResponse::ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(Return(ReferrerChainProvider::SUCCESS));

  chrome::cros::reporting::proto::EventInitiatorInfo initiator;
  ExtensionTelemetryReportRequest::ExtensionInfo* extension_info =
      initiator.mutable_chrome_extension();
  extension_info->set_id("abcdefghijklmnopabcdefghijklmnop");
  extension_info->set_name("Test Extension");
  extension_info->set_version("1.2.3");
  event_initiator_ = initiator;
  const SessionID tab_id = SessionID::NewUnique();

  base::RunLoop run_loop;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}), tab_id,
      /*referring_app_info=*/std::nullopt);

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&request_validated](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        ASSERT_TRUE(request_proto.has_initiator());
        ASSERT_TRUE(request_proto.initiator().has_chrome_extension());
        const auto& chrome_extension =
            request_proto.initiator().chrome_extension();
        EXPECT_EQ("abcdefghijklmnopabcdefghijklmnop", chrome_extension.id());
        EXPECT_EQ("Test Extension", chrome_extension.name());
        EXPECT_EQ("1.2.3", chrome_extension.version());
        request_validated = true;
      }));

  FulfillAccessTokenRequest("access_token_string");
  run_loop.Run();

  EXPECT_TRUE(request_validated);
  // The service resolves the initiator for the tab being navigated.
  EXPECT_THAT(event_initiator_tab_ids_, testing::ElementsAre(tab_id));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_RequestCarriesCdpExternalProcessInitiator) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::SAFE,
                        RTLookupResponse::ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(Return(ReferrerChainProvider::SUCCESS));

  chrome::cros::reporting::proto::EventInitiatorInfo initiator;
  chrome::cros::reporting::proto::ExternalProcessInfo::ExternalProcess*
      external_process =
          initiator.mutable_external_process_info()->add_external_processes();
  external_process->set_transport_type(
      chrome::cros::reporting::proto::ExternalProcessInfo::
          TRANSPORT_TYPE_WEBSOCKET);
  chrome::cros::reporting::proto::ProcessNode* node =
      external_process->add_process_nodes();
  node->set_process_id(4242);
  node->set_parent_process_id(100);
  node->set_executable_path("/usr/bin/node");
  node->set_script_path("/tmp/puppeteer_agent.js");
  event_initiator_ = initiator;
  const SessionID tab_id = SessionID::NewUnique();

  base::RunLoop run_loop;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}), tab_id,
      /*referring_app_info=*/std::nullopt);

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&request_validated](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        ASSERT_TRUE(request_proto.has_initiator());
        EXPECT_FALSE(request_proto.initiator().has_chrome_extension());
        EXPECT_FALSE(request_proto.initiator().has_browser_feature_info());
        ASSERT_TRUE(request_proto.initiator().has_external_process_info());
        const auto& process_info =
            request_proto.initiator().external_process_info();
        ASSERT_EQ(1, process_info.external_processes_size());
        const auto& process = process_info.external_processes(0);
        EXPECT_EQ(chrome::cros::reporting::proto::ExternalProcessInfo::
                      TRANSPORT_TYPE_WEBSOCKET,
                  process.transport_type());
        ASSERT_EQ(1, process.process_nodes_size());
        EXPECT_EQ(4242, process.process_nodes(0).process_id());
        EXPECT_EQ(100, process.process_nodes(0).parent_process_id());
        EXPECT_EQ("/usr/bin/node", process.process_nodes(0).executable_path());
        EXPECT_EQ("/tmp/puppeteer_agent.js",
                  process.process_nodes(0).script_path());
        request_validated = true;
      }));

  FulfillAccessTokenRequest("access_token_string");
  run_loop.Run();

  EXPECT_TRUE(request_validated);
  EXPECT_THAT(event_initiator_tab_ids_, testing::ElementsAre(tab_id));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_RequestCarriesCdpBrowserFeatureInitiator) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::SAFE,
                        RTLookupResponse::ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(Return(ReferrerChainProvider::SUCCESS));

  chrome::cros::reporting::proto::EventInitiatorInfo initiator;
  initiator.mutable_browser_feature_info()->set_feature_type(
      chrome::cros::reporting::proto::BrowserFeatureInfo::
          FEATURE_TYPE_DEVTOOLS_UI);
  event_initiator_ = initiator;
  const SessionID tab_id = SessionID::NewUnique();

  base::RunLoop run_loop;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}), tab_id,
      /*referring_app_info=*/std::nullopt);

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&request_validated](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        ASSERT_TRUE(request_proto.has_initiator());
        EXPECT_FALSE(request_proto.initiator().has_chrome_extension());
        EXPECT_FALSE(request_proto.initiator().has_external_process_info());
        ASSERT_TRUE(request_proto.initiator().has_browser_feature_info());
        EXPECT_EQ(
            chrome::cros::reporting::proto::BrowserFeatureInfo::
                FEATURE_TYPE_DEVTOOLS_UI,
            request_proto.initiator().browser_feature_info().feature_type());
        request_validated = true;
      }));

  FulfillAccessTokenRequest("access_token_string");
  run_loop.Run();

  EXPECT_TRUE(request_validated);
  EXPECT_THAT(event_initiator_tab_ids_, testing::ElementsAre(tab_id));
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_NoInitiatorLeavesFieldUnset) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::SAFE,
                        RTLookupResponse::ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(Return(ReferrerChainProvider::SUCCESS));

  // The callback reports no initiator (e.g. a human-driven navigation).
  event_initiator_ = std::nullopt;

  base::RunLoop run_loop;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::NewUnique(), /*referring_app_info=*/std::nullopt);

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&request_validated](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        // Left unset so the server can distinguish "no actor / human" from an
        // explicit actor.
        EXPECT_FALSE(request_proto.has_initiator());
        request_validated = true;
      }));

  FulfillAccessTokenRequest("access_token_string");
  run_loop.Run();

  EXPECT_TRUE(request_validated);
}

TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceTest,
       TestStartLookup_InvalidTabIdSkipsInitiatorLookup) {
  GURL url("http://example.test/");
  SetUpRTLookupResponse(RTLookupResponse::ThreatInfo::SAFE,
                        RTLookupResponse::ThreatInfo::THREAT_TYPE_UNSPECIFIED,
                        60, "example.test/",
                        RTLookupResponse::ThreatInfo::COVERING_MATCH);
  SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  EXPECT_CALL(*referrer_chain_provider_,
              IdentifyReferrerChainByPendingEventURL(_, _, _))
      .WillOnce(Return(ReferrerChainProvider::SUCCESS));

  chrome::cros::reporting::proto::EventInitiatorInfo initiator;
  initiator.mutable_chrome_extension()->set_id(
      "abcdefghijklmnopabcdefghijklmnop");
  event_initiator_ = initiator;

  base::RunLoop run_loop;
  base::MockCallback<RTLookupResponseCallback> response_callback;
  EXPECT_CALL(response_callback, Run(/*is_rt_lookup_successful=*/true,
                                     /*is_cached_response=*/false, _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  enterprise_rt_service()->StartLookup(
      url, response_callback.Get(), content::GetIOThreadTaskRunner({}),
      SessionID::InvalidValue(), /*referring_app_info=*/std::nullopt);

  bool request_validated = false;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&request_validated](const network::ResourceRequest& request) {
        RTLookupRequest request_proto;
        ASSERT_TRUE(GetRequestProto(request, &request_proto));
        EXPECT_FALSE(request_proto.has_initiator());
        request_validated = true;
      }));

  FulfillAccessTokenRequest("access_token_string");
  run_loop.Run();

  EXPECT_TRUE(request_validated);
  // Without a tab there is nothing to resolve, so the callback is not run.
  EXPECT_TRUE(event_initiator_tab_ids_.empty());
}

}  // namespace safe_browsing
