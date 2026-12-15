// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <optional>
#import <string>

#import "base/files/scoped_temp_dir.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/path_service.h"
#import "base/run_loop.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/testing_pref_service.h"
#import "components/safe_browsing/core/browser/db/database_manager.h"
#import "components/safe_browsing/core/browser/db/sb_database.h"
#import "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#import "components/safe_browsing/core/browser/db/sb_test_util.h"
#import "components/safe_browsing/core/browser/db/util.h"
#import "components/safe_browsing/core/browser/db/v4_get_hash_protocol_manager.h"
#import "components/safe_browsing/core/browser/db/v5_get_hash_protocol_manager.h"
#import "components/safe_browsing/core/browser/db/v5_search_hashes_cache.h"
#import "components/safe_browsing/core/browser/hashprefix_realtime/hash_realtime_service.h"
#import "components/safe_browsing/core/browser/hashprefix_realtime/ohttp_key_service.h"
#import "components/safe_browsing/core/browser/realtime/url_lookup_service.h"
#import "components/safe_browsing/core/browser/safe_browsing_token_fetcher.h"
#import "components/safe_browsing/core/browser/url_checker/safe_browsing_url_checker_impl.h"
#import "components/safe_browsing/core/browser/verdict_cache_manager.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/proto/realtimeapi.pb.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/safe_browsing/core/common/safebrowsing_constants.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "components/unified_consent/pref_names.h"
#import "components/unified_consent/unified_consent_service.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_client.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_service_impl.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "services/network/public/cpp/simple_url_loader.h"
#import "testing/platform_test.h"

namespace variations {
class VariationsService;
}

namespace {

const char kSafePage[] = "https://example.test/safe.html";
const char kMalwarePage[] = "https://unsafe.test/malware.html";

class TestOhttpKeyService : public safe_browsing::OhttpKeyService {
 public:
  TestOhttpKeyService()
      : safe_browsing::OhttpKeyService(
            /*url_loader_factory=*/nullptr,
            /*pref_service=*/nullptr,
            /*local_state=*/nullptr,
            /*country_getter=*/
            base::BindRepeating(
                []() -> std::optional<std::string> { return std::nullopt; }),
            /*are_background_lookups_allowed=*/true) {}

  void GetOhttpKey(safe_browsing::OhttpKeyService::Callback callback) override {
    std::move(callback).Run(std::nullopt);
  }

  void NotifyLookupResponse(const std::string& key,
                            int response_code) override {}
};

class TestUrlCheckerClient {
 public:
  TestUrlCheckerClient(SafeBrowsingService* safe_browsing_service,
                       web::BrowserState* browser_state,
                       SafeBrowsingClient* safe_browsing_client)
      : safe_browsing_service_(safe_browsing_service),
        safe_browsing_client_(safe_browsing_client) {
    SafeBrowsingQueryManager::CreateForWebState(&web_state_,
                                                safe_browsing_client_);
    SafeBrowsingUrlAllowList::CreateForWebState(&web_state_);
    SafeBrowsingUnsafeResourceContainer::CreateForWebState(&web_state_);
    web_state_.SetBrowserState(browser_state);
  }

  ~TestUrlCheckerClient() = default;

  TestUrlCheckerClient(const TestUrlCheckerClient&) = delete;
  TestUrlCheckerClient& operator=(const TestUrlCheckerClient&) = delete;

  bool url_is_unsafe() const { return url_is_unsafe_; }

  safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check()
      const {
    return performed_check_;
  }

  void CheckUrl(const GURL& url) {
    result_pending_ = true;
    url_checker_ = safe_browsing_service_->CreateUrlChecker(
        network::mojom::RequestDestination::kDocument, &web_state_,
        safe_browsing_client_);
    CheckUrlOnUIThread(url);
  }

  void CheckUrlWithSyncChecker(const GURL& url) {
    result_pending_ = true;
    url_checker_ = safe_browsing_service_->CreateSyncChecker(
        network::mojom::RequestDestination::kDocument, &web_state_,
        safe_browsing_client_);
    CheckUrlOnUIThread(url);
  }

  void CheckUrlWithAsyncChecker(const GURL& url) {
    result_pending_ = true;
    url_checker_ = safe_browsing_service_->CreateAsyncChecker(
        network::mojom::RequestDestination::kDocument, &web_state_,
        safe_browsing_client_);
    CheckUrlOnUIThread(url);
  }

  bool result_pending() const { return result_pending_; }

  void WaitForResult() {
    while (result_pending()) {
      base::RunLoop().RunUntilIdle();
    }
  }

 private:
  void CheckUrlOnUIThread(const GURL& url) {
    url_checker_->CheckUrl(
        url, "GET",
        base::BindOnce(&TestUrlCheckerClient::OnCheckUrlResult,
                       base::Unretained(this)));
  }

  void OnCheckUrlResult(
      bool proceed,
      bool showed_interstitial,
      bool has_post_commit_interstitial_skipped,
      safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck
          performed_check) {
    url_is_unsafe_ = !proceed;
    result_pending_ = false;
    performed_check_ = performed_check;
    url_checker_.reset();
  }

  void CheckDone() { result_pending_ = false; }

  bool result_pending_ = false;
  bool url_is_unsafe_ = false;
  safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check_ =
      safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck::kUnknown;
  raw_ptr<SafeBrowsingService> safe_browsing_service_;
  web::FakeWebState web_state_;
  std::unique_ptr<safe_browsing::SafeBrowsingUrlCheckerImpl> url_checker_;
  raw_ptr<SafeBrowsingClient> safe_browsing_client_;
};

class TestRealtimeUrlLookupService
    : public safe_browsing::RealTimeUrlLookupService {
 public:
  TestRealtimeUrlLookupService(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      safe_browsing::VerdictCacheManager* cache_manager,
      base::RepeatingCallback<safe_browsing::ChromeUserPopulation()>
          get_user_population_callback,
      PrefService* pref_service,
      std::unique_ptr<safe_browsing::SafeBrowsingTokenFetcher> token_fetcher,
      const ClientConfiguredForTokenFetchesCallback&
          client_token_config_callback,
      bool is_off_the_record,
      base::RepeatingCallback<variations::VariationsService*()>
          variations_service_getter,
      base::RepeatingCallback<base::Time()>
          min_allowed_timestamp_for_referrer_chains_getter,
      safe_browsing::ReferrerChainProvider* referrer_chain_provider,
      WebUIDelegate* delegate)
      : safe_browsing::RealTimeUrlLookupService(
            url_loader_factory,
            cache_manager,
            get_user_population_callback,
            pref_service,
            std::move(token_fetcher),
            client_token_config_callback,
            is_off_the_record,
            variations_service_getter,
            min_allowed_timestamp_for_referrer_chains_getter,
            referrer_chain_provider,
            delegate,
            /*intelligent_scan_delegate=*/nullptr,
            // iOS doesn't support referrer chains yet.
            /*network_context_getter=*/base::NullCallback()) {}

  bool CanCheckSafeBrowsingDb() const override {
    return can_check_safe_browsing_db_;
  }

  bool CanCheckSafeBrowsingHighConfidenceAllowlist() const override {
    return can_check_hc_allow_list_;
  }

  void set_can_check_safe_browsing_db(bool value) {
    can_check_safe_browsing_db_ = value;
  }

  void set_can_check_high_confidence_allow_list(bool value) {
    can_check_hc_allow_list_ = value;
  }

 private:
  bool can_check_safe_browsing_db_ = true;
  bool can_check_hc_allow_list_ = true;
};

class DummyDatabaseManagerClient
    : public safe_browsing::SafeBrowsingDatabaseManager::Client {
 public:
  DummyDatabaseManagerClient()
      : safe_browsing::SafeBrowsingDatabaseManager::Client(
            GetPassKeyForTesting()) {}

  ~DummyDatabaseManagerClient() override = default;

  base::WeakPtr<safe_browsing::V5GetHashProtocolManager>
  GetV5GetHashProtocolManager() override {
    return nullptr;
  }
};

}  // namespace

class SafeBrowsingServiceTest : public PlatformTest,
                                public ::testing::WithParamInterface<bool> {
 public:
  SafeBrowsingServiceTest()
      : SafeBrowsingServiceTest(/*enable_hash_prefix_realtime=*/std::nullopt,
                                /*enable_suspicious_site_warnings=*/false) {}

  SafeBrowsingServiceTest(std::optional<bool> enable_hash_prefix_realtime,
                          bool enable_suspicious_site_warnings)
      : browser_state_(new web::FakeBrowserState()) {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (IsV5Enabled()) {
      enabled_features.push_back(safe_browsing::kLocalListsUseSBv5);
    } else {
      disabled_features.push_back(safe_browsing::kLocalListsUseSBv5);
    }
    if (enable_hash_prefix_realtime.has_value()) {
      if (enable_hash_prefix_realtime.value()) {
        enabled_features.push_back(safe_browsing::kHashPrefixRealTimeLookups);
      } else {
        disabled_features.push_back(safe_browsing::kHashPrefixRealTimeLookups);
      }
    }
    if (enable_suspicious_site_warnings) {
      enabled_features.push_back(safe_browsing::kSuspiciousSiteWarnings);
    }
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);

    store_factory_ = new safe_browsing::TestSBStoreFactory();
    safe_browsing::SBDatabase::RegisterStoreFactoryForTest(
        base::WrapUnique(store_factory_.get()));

    sb_db_factory_ = new safe_browsing::TestSBDatabaseFactory();
    safe_browsing::SBDatabase::RegisterDatabaseFactoryForTest(
        base::WrapUnique(sb_db_factory_.get()));

    if (!IsV5Enabled()) {
      v4_get_hash_factory_ =
          new safe_browsing::TestV4GetHashProtocolManagerFactory();
      safe_browsing::V4GetHashProtocolManager::RegisterFactory(
          base::WrapUnique(v4_get_hash_factory_.get()));
    }

    HostContentSettingsMap::RegisterProfilePrefs(pref_service_.registry());
    safe_browsing::RegisterProfilePrefs(pref_service_.registry());
    unified_consent::UnifiedConsentService::RegisterPrefs(
        pref_service_.registry());

    safe_browsing_service_ = base::MakeRefCounted<SafeBrowsingServiceImpl>();
    safe_browsing_client_ =
        std::make_unique<FakeSafeBrowsingClient>(&pref_service_);

    CHECK(temp_dir_.CreateUniqueTempDir());
    safe_browsing_service_->Initialize(temp_dir_.GetPath());
    safe_browsing_service_->OnBrowserStateCreated(&pref_service_, nullptr);
    base::RunLoop().RunUntilIdle();

    ohttp_key_service_ = std::make_unique<TestOhttpKeyService>();
    v5_cache_ = std::make_unique<safe_browsing::V5SearchHashesCache>(
        /*history_service=*/nullptr);
    hash_real_time_service_ =
        std::make_unique<safe_browsing::HashRealTimeService>(
            base::BindRepeating(
                []() -> network::mojom::NetworkContext* { return nullptr; }),
            v5_cache_.get(), ohttp_key_service_.get(),
            /*webui_delegate=*/nullptr,
            /*profile_mode_suffix=*/"Regular");
    safe_browsing_client_->set_hash_real_time_service(
        hash_real_time_service_.get());

    v5_get_hash_protocol_manager_ =
        std::make_unique<safe_browsing::V5GetHashProtocolManager>(
            safe_browsing_service_->GetURLLoaderFactory(),
            safe_browsing::GetTestSBProtocolConfig(), v5_cache_.get(),
            /*webui_delegate=*/nullptr);
    safe_browsing_client_->set_v5_get_hash_protocol_manager(
        v5_get_hash_protocol_manager_.get());

    SetupUrlLookupService();
  }

  bool IsV5Enabled() const { return GetParam(); }

  SafeBrowsingServiceTest(const SafeBrowsingServiceTest&) = delete;
  SafeBrowsingServiceTest& operator=(const SafeBrowsingServiceTest&) = delete;

  ~SafeBrowsingServiceTest() override {
    safe_browsing_service_->ShutDown();
    if (host_content_settings_map_) {
      host_content_settings_map_->ShutdownOnUIThread();
    }

    safe_browsing::V4GetHashProtocolManager::RegisterFactory(nullptr);
    safe_browsing::SBDatabase::RegisterDatabaseFactoryForTest(nullptr);
    safe_browsing::SBDatabase::RegisterStoreFactoryForTest(nullptr);
    // Reset static artificial cached URL state to avoid leaks between tests.
    safe_browsing::V5SearchHashesCache::ResetHasArtificialCachedUrlForTesting();
  }

  void MarkUrlAsMalware(const GURL& bad_url) {
    MarkUrlAsMalwareOnUIThread(bad_url);
  }

  // Adds the given `safe_url` to the allowlist used by real-time checks.
  void MarkUrlAsRealTimeSafe(const GURL& safe_url) {
    MarkUrlAsSafeOnUIThread(safe_url);
  }

  // Caches the given `bad_url` as unsafe in the VerdictCacheManager used by
  // real-time checks.
  void MarkUrlAsRealTimeUnsafe(const GURL& bad_url) {
    safe_browsing::RTLookupResponse response;
    safe_browsing::RTLookupResponse::ThreatInfo* threat_info =
        response.add_threat_info();
    threat_info->set_verdict_type(
        safe_browsing::RTLookupResponse::ThreatInfo::DANGEROUS);
    threat_info->set_threat_type(
        safe_browsing::RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING);
    threat_info->set_cache_duration_sec(100);
    threat_info->set_cache_expression_using_match_type(bad_url.GetHost() + "/");
    threat_info->set_cache_expression_match_type(
        safe_browsing::RTLookupResponse::ThreatInfo::COVERING_MATCH);
    verdict_cache_manager_->CacheRealTimeUrlVerdict(response,
                                                    base::Time::Now());
  }

  // Caches `suspicious_url` as a warnable suspicious site (`ThreatInfo::WARN`
  // + `ThreatInfo::SOCIAL_ENGINEERING`) in `VerdictCacheManager`.
  void MarkUrlAsRealTimeSuspicious(const GURL& suspicious_url) {
    safe_browsing::RTLookupResponse response;
    safe_browsing::RTLookupResponse::ThreatInfo* threat_info =
        response.add_threat_info();
    threat_info->set_verdict_type(
        safe_browsing::RTLookupResponse::ThreatInfo::WARN);
    threat_info->set_threat_type(
        safe_browsing::RTLookupResponse::ThreatInfo::SOCIAL_ENGINEERING);
    threat_info->set_cache_duration_sec(100);
    threat_info->set_cache_expression_using_match_type(
        suspicious_url.GetHost() + "/");
    threat_info->set_cache_expression_match_type(
        safe_browsing::RTLookupResponse::ThreatInfo::COVERING_MATCH);
    verdict_cache_manager_->CacheRealTimeUrlVerdict(response,
                                                    base::Time::Now());
  }

 protected:
  void SetUpVerdict(GURL url, bool is_unsafe) {
    v5_cache_->CacheArtificialV5SearchHashesLookupVerdict(url.spec(),
                                                          is_unsafe);
  }

  void SetUpVerdict(GURL url, safe_browsing::V5::ThreatType threat_type) {
    v5_cache_->CacheArtificialV5SearchHashesLookupVerdict(
        url, threat_type, /*is_warn_only=*/false);
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  scoped_refptr<SafeBrowsingService> safe_browsing_service_;
  std::unique_ptr<web::FakeBrowserState> browser_state_;
  safe_browsing::hash_realtime_utils::GoogleChromeBrandingPretenderForTesting
      apply_branding_;
  base::test::ScopedFeatureList scoped_feature_list_;
  web::FakeWebState web_state_;
  std::unique_ptr<TestOhttpKeyService> ohttp_key_service_;
  std::unique_ptr<safe_browsing::V5SearchHashesCache> v5_cache_;
  std::unique_ptr<safe_browsing::HashRealTimeService> hash_real_time_service_;
  std::unique_ptr<TestRealtimeUrlLookupService> lookup_service_;
  std::unique_ptr<safe_browsing::V5GetHashProtocolManager>
      v5_get_hash_protocol_manager_;
  std::unique_ptr<FakeSafeBrowsingClient> safe_browsing_client_;

 private:
  void MarkUrlAsMalwareOnUIThread(const GURL& bad_url) {
    safe_browsing::FullHashInfo full_hash_info =
        safe_browsing::GetFullHashInfoWithMetadata(
            bad_url, safe_browsing::GetUrlMalwareId(),
            safe_browsing::ThreatMetadata());
    sb_db_factory_->MarkPrefixAsBad(safe_browsing::GetUrlMalwareId(),
                                    full_hash_info.full_hash);
    if (IsV5Enabled()) {
      SetUpVerdict(bad_url, safe_browsing::V5::ThreatType::MALWARE);
    } else {
      v4_get_hash_factory_->AddToFullHashCache(full_hash_info);
    }
  }

  void MarkUrlAsSafeOnUIThread(const GURL& bad_url) {
    safe_browsing::FullHashInfo full_hash_info =
        safe_browsing::GetFullHashInfoWithMetadata(
            bad_url, safe_browsing::GetUrlMalwareId(),
            safe_browsing::ThreatMetadata());
    sb_db_factory_->MarkPrefixAsBad(
        safe_browsing::GetUrlHighConfidenceAllowlistId(),
        full_hash_info.full_hash);
    if (IsV5Enabled()) {
      SetUpVerdict(bad_url, safe_browsing::V5::ThreatType::MALWARE);
    } else {
      v4_get_hash_factory_->AddToFullHashCache(full_hash_info);
    }
  }

  void SetupUrlLookupService() {
    host_content_settings_map_ = base::MakeRefCounted<HostContentSettingsMap>(
        &pref_service_, /*is_off_the_record=*/false,
        /*store_last_modified=*/false, /*restore_session=*/false,
        /*should_record_metrics=*/false);
    verdict_cache_manager_ =
        std::make_unique<safe_browsing::VerdictCacheManager>(
            /*history_service=*/nullptr, host_content_settings_map_.get(),
            &pref_service_, /*sync_observer=*/nullptr);
    lookup_service_ = std::make_unique<TestRealtimeUrlLookupService>(
        safe_browsing_service_->GetURLLoaderFactory(),
        verdict_cache_manager_.get(), base::BindRepeating([] {
          safe_browsing::ChromeUserPopulation population;
          return population;
        }),
        &pref_service_,
        /*token_fetcher=*/nullptr,
        base::BindRepeating([](bool) { return false; }),
        /*is_off_the_record=*/false,
        /*variations_service_getter=*/
        base::BindRepeating(
            []() -> variations::VariationsService* { return nullptr; }),
        /*min_allowed_timestamp_for_referrer_chains_getter=*/
        base::NullCallback(),
        /*referrer_chain_provider=*/nullptr,
        /*webui_delegate=*/nullptr);
    safe_browsing_client_->set_real_time_url_lookup_service(
        lookup_service_.get());
  }

  base::ScopedTempDir temp_dir_;

  // Owned by SBDatabase.
  raw_ptr<safe_browsing::TestSBDatabaseFactory, DanglingUntriaged>
      sb_db_factory_;
  // Owned by V4GetHashProtocolManager.
  raw_ptr<safe_browsing::TestV4GetHashProtocolManagerFactory, DanglingUntriaged>
      v4_get_hash_factory_;
  // Owned by SBDatabase.
  raw_ptr<safe_browsing::TestSBStoreFactory, DanglingUntriaged> store_factory_;
  scoped_refptr<HostContentSettingsMap> host_content_settings_map_;
  std::unique_ptr<safe_browsing::VerdictCacheManager> verdict_cache_manager_;
};

TEST_P(SafeBrowsingServiceTest, SafeAndUnsafePages) {
  // Verify that queries to the Safe Browsing database owned by
  // SafeBrowsingService receive responses.
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());
  GURL safe_url = GURL(kSafePage);
  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  GURL unsafe_url = GURL(kMalwarePage);
  MarkUrlAsMalware(unsafe_url);
  client.CheckUrl(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Disable Safe Browsing, and ensure that unsafe URLs are no longer flagged.
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, false);
  client.CheckUrl(unsafe_url);
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

TEST_P(SafeBrowsingServiceTest, SafeAndUnsafePagesWithSyncChecker) {
  // Verify that queries to the Safe Browsing database owned by
  // SafeBrowsingService receive responses.
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());
  GURL safe_url = GURL(kSafePage);
  client.CheckUrlWithSyncChecker(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  GURL unsafe_url = GURL(kMalwarePage);
  MarkUrlAsMalware(unsafe_url);
  client.CheckUrlWithSyncChecker(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Disable Safe Browsing, and ensure that unsafe URLs are no longer flagged.
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, false);
  client.CheckUrlWithSyncChecker(unsafe_url);
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

TEST_P(SafeBrowsingServiceTest, SafeAndUnsafePagesWithAsyncChecker) {
  // Verify that queries to the Safe Browsing database owned by
  // SafeBrowsingService receive responses.
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());
  GURL safe_url = GURL(kSafePage);
  client.CheckUrlWithAsyncChecker(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  GURL unsafe_url = GURL(kMalwarePage);
  MarkUrlAsMalware(unsafe_url);
  client.CheckUrlWithAsyncChecker(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Disable Safe Browsing, and ensure that unsafe URLs are no longer flagged.
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, false);
  client.CheckUrlWithAsyncChecker(unsafe_url);
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

// Tests that URLs belonging to domains configured in the
// `SafeBrowsingAllowlistDomains` pref bypass Safe Browsing checks across sync
// and async checkers.
TEST_P(SafeBrowsingServiceTest, AllowlistDomainsBypassesChecks) {
  // Check a safe URL first to wait for the background database initialization
  // to complete before calling `MarkUrlAsMalware()`.
  {
    TestUrlCheckerClient client(safe_browsing_service_.get(),
                                browser_state_.get(),
                                safe_browsing_client_.get());
    client.CheckUrl(GURL(kSafePage));
    client.WaitForResult();
    ASSERT_FALSE(client.url_is_unsafe());
  }

  GURL unsafe_url = GURL(kMalwarePage);
  MarkUrlAsMalware(unsafe_url);

  // Without allowlist, unsafe URL is flagged.
  {
    TestUrlCheckerClient client(safe_browsing_service_.get(),
                                browser_state_.get(),
                                safe_browsing_client_.get());
    client.CheckUrl(unsafe_url);
    ASSERT_TRUE(client.result_pending());
    client.WaitForResult();
    ASSERT_FALSE(client.result_pending());
    ASSERT_TRUE(client.url_is_unsafe());
  }

  // Set allowlist pref to include the host of `unsafe_url`.
  pref_service_.SetList(prefs::kSafeBrowsingAllowlistDomains,
                        base::ListValue().Append(unsafe_url.host()));

  // `CheckUrl()` should now skip the check for the allowlisted domain.
  {
    TestUrlCheckerClient client(safe_browsing_service_.get(),
                                browser_state_.get(),
                                safe_browsing_client_.get());
    client.CheckUrl(unsafe_url);
    EXPECT_FALSE(client.result_pending());
    EXPECT_FALSE(client.url_is_unsafe());
    EXPECT_EQ(safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck::
                  kCheckSkipped,
              client.performed_check());
  }

  // `CheckUrlWithSyncChecker()` should also skip the check.
  {
    TestUrlCheckerClient client(safe_browsing_service_.get(),
                                browser_state_.get(),
                                safe_browsing_client_.get());
    client.CheckUrlWithSyncChecker(unsafe_url);
    EXPECT_FALSE(client.result_pending());
    EXPECT_FALSE(client.url_is_unsafe());
    EXPECT_EQ(safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck::
                  kCheckSkipped,
              client.performed_check());
  }

  // `CheckUrlWithAsyncChecker()` should also skip the check.
  {
    TestUrlCheckerClient client(safe_browsing_service_.get(),
                                browser_state_.get(),
                                safe_browsing_client_.get());
    client.CheckUrlWithAsyncChecker(unsafe_url);
    EXPECT_FALSE(client.result_pending());
    EXPECT_FALSE(client.url_is_unsafe());
    EXPECT_EQ(safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck::
                  kCheckSkipped,
              client.performed_check());
  }

  // Clearing the allowlist pref should reinstate unsafe URL flagging.
  pref_service_.SetList(prefs::kSafeBrowsingAllowlistDomains,
                        base::ListValue());
  {
    TestUrlCheckerClient client(safe_browsing_service_.get(),
                                browser_state_.get(),
                                safe_browsing_client_.get());
    client.CheckUrl(unsafe_url);
    EXPECT_TRUE(client.result_pending());
    client.WaitForResult();
    EXPECT_FALSE(client.result_pending());
    EXPECT_TRUE(client.url_is_unsafe());
  }
}

// Verifies that safe and unsafe URLs are identified correctly when real-time
// lookups are enabled, and that opting out of real-time checks works as
// expected.
TEST_P(SafeBrowsingServiceTest, RealTimeSafeAndUnsafePages) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to make sure the Safe Browsing database has
  // been initialized, before calling into functions that mark URLs as safe
  // or unsafe in the database.
  GURL safe_url(kSafePage);
  client.CheckUrl(safe_url);
  client.WaitForResult();

  // Opt into real-time checks.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  base::HistogramTester histogram_tester;
  MarkUrlAsRealTimeSafe(safe_url);
  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
  histogram_tester.ExpectUniqueSample("SafeBrowsing.RT.LocalMatch.Result",
                                      /*sample=*/true,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.RT.LocalMatch.Result.Consumer",
      /*sample=*/true,
      /*expected_bucket_count=*/1);

  GURL unsafe_url(kMalwarePage);
  MarkUrlAsRealTimeUnsafe(unsafe_url);
  client.CheckUrl(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Opt out of real-time checks, and ensure that unsafe URLs are no longer
  // flagged.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, false);
  client.CheckUrl(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

// Verifies that real time url checks do not query the high confidence allow
// list when disabled.
TEST_P(SafeBrowsingServiceTest, RealTimeSkipsHighConfidenceAllowList) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to make sure the Safe Browsing database has
  // been initialized, before calling into functions that mark URLs as safe
  // or unsafe in the database.
  GURL safe_url(kSafePage);
  client.CheckUrl(safe_url);
  client.WaitForResult();

  // Opt into real-time checks.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  // Cache an unsafe result for a real time check of `safe_url`.
  MarkUrlAsRealTimeUnsafe(safe_url);
  // Set the url as safe in the high confidence allow list.
  MarkUrlAsRealTimeSafe(safe_url);

  // Checking the url should return a safe result coming from the high
  // confidence allow list.
  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  // Disabling access to the allow list will make subsequent checks returning
  // unsafe results from the cached real time veredict.
  lookup_service_->set_can_check_safe_browsing_db(false);
  lookup_service_->set_can_check_high_confidence_allow_list(true);

  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  lookup_service_->set_can_check_safe_browsing_db(true);
  lookup_service_->set_can_check_high_confidence_allow_list(false);

  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Checking the allow list should be allowed if real time checks are disabled.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, false);
  lookup_service_->set_can_check_safe_browsing_db(false);
  lookup_service_->set_can_check_high_confidence_allow_list(false);

  // Checking the url should return a safe result coming from the high
  // confidence allow list.
  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

// Verifies that safe and unsafe URLs are identified correctly for when a sync
// checker is used. A sync checker shouldn't be able to detect unsafe pages
// related to real time checks.
TEST_P(SafeBrowsingServiceTest, RealTimeSafeAndUnsafePagesWithSyncChecker) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to make sure the Safe Browsing database has
  // been initialized, before calling into functions that mark URLs as safe
  // or unsafe in the database.
  GURL safe_url(kSafePage);
  client.CheckUrlWithSyncChecker(safe_url);
  client.WaitForResult();

  // Opt into real-time checks.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  MarkUrlAsRealTimeSafe(safe_url);
  client.CheckUrlWithSyncChecker(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  GURL unsafe_url(kMalwarePage);
  MarkUrlAsRealTimeUnsafe(unsafe_url);
  client.CheckUrlWithSyncChecker(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  // Opt out of real-time checks, and ensure that unsafe URLs continue to be
  // unflagged.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, false);
  client.CheckUrlWithSyncChecker(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

// Verifies that safe and unsafe URLs are identified correctly for when an async
// checker is used. An async checker should detect unsafe pages related to real
// time checks.
TEST_P(SafeBrowsingServiceTest, RealTimeSafeAndUnsafePagesWithAsyncChecker) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to make sure the Safe Browsing database has
  // been initialized, before calling into functions that mark URLs as safe
  // or unsafe in the database.
  GURL safe_url(kSafePage);
  client.CheckUrlWithAsyncChecker(safe_url);
  client.WaitForResult();

  // Opt into real-time checks.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  base::HistogramTester histogram_tester;
  MarkUrlAsRealTimeSafe(safe_url);
  client.CheckUrlWithAsyncChecker(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
  histogram_tester.ExpectBucketCount("SafeBrowsing.RT.LocalMatch.Result",
                                     /*sample=*/true,
                                     /*expected_bucket_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.RT.LocalMatch.Result.Consumer",
      /*sample=*/true,
      /*expected_bucket_count=*/1);

  GURL unsafe_url(kMalwarePage);
  MarkUrlAsRealTimeUnsafe(unsafe_url);
  client.CheckUrlWithAsyncChecker(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Opt out of real-time checks, and ensure that unsafe URLs are no longer
  // flagged.
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, false);
  client.CheckUrlWithAsyncChecker(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

TEST_P(SafeBrowsingServiceTest,
       RealTimeSafeAndUnsafePagesWithEnhancedProtection) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to make sure the Safe Browsing database has
  // been initialized, before calling into functions that mark URLs as safe
  // or unsafe in the database.
  GURL safe_url(kSafePage);
  client.CheckUrl(safe_url);
  client.WaitForResult();

  // Opt into real-time checks.
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnhanced, true);

  MarkUrlAsRealTimeSafe(safe_url);
  client.CheckUrl(safe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());

  GURL unsafe_url(kMalwarePage);
  MarkUrlAsRealTimeUnsafe(unsafe_url);
  client.CheckUrl(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());

  // Opt out of real-time checks, and ensure that unsafe URLs are no longer
  // flagged.
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnhanced, false);
  client.CheckUrl(unsafe_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
}

// Verifies that cookies are persisted across calls to
// SafeBrowsingServiceImpl::GetURLLoaderFactory.
TEST_P(SafeBrowsingServiceTest, PersistentCookies) {
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  net::test_server::RegisterDefaultHandlers(&server);
  ASSERT_TRUE(server.Start());
  std::string cookie = "test=123";
  std::unique_ptr<network::ResourceRequest> resource_request =
      std::make_unique<network::ResourceRequest>();

  // Set a cookie that expires in an hour.
  resource_request->url = server.GetURL("/set-cookie?" + cookie +
                                        ";max-age=3600;SameSite=None;Secure");
  std::unique_ptr<network::SimpleURLLoader> url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       TRAFFIC_ANNOTATION_FOR_TESTS);
  base::RunLoop run_loop1;
  url_loader->DownloadHeadersOnly(
      safe_browsing_service_->GetURLLoaderFactory().get(),
      base::BindLambdaForTesting(
          [&](scoped_refptr<net::HttpResponseHeaders> headers) {
            run_loop1.Quit();
          }));
  run_loop1.Run();

  // Make another request to the same site, and verify that the cookie is still
  // set.
  resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = server.GetURL("/echoheader?Cookie");
  url_loader = network::SimpleURLLoader::Create(std::move(resource_request),
                                                TRAFFIC_ANNOTATION_FOR_TESTS);
  base::RunLoop run_loop2;
  url_loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      safe_browsing_service_->GetURLLoaderFactory().get(),
      base::BindLambdaForTesting([&](std::optional<std::string> body) {
        EXPECT_NE(std::string::npos, body->find(cookie));
        run_loop2.Quit();
      }));
  run_loop2.Run();
}

// Verifies that cookies are cleared when ClearCookies() is called with a
// time range of all-time, but not otherwise.
TEST_P(SafeBrowsingServiceTest, ClearCookies) {
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  net::test_server::RegisterDefaultHandlers(&server);
  ASSERT_TRUE(server.Start());
  std::string cookie = "test=123";
  std::unique_ptr<network::ResourceRequest> resource_request =
      std::make_unique<network::ResourceRequest>();

  // Set a cookie that expires in an hour.
  resource_request->url = server.GetURL("/set-cookie?" + cookie +
                                        ";max-age=3600;SameSite=None;Secure");
  std::unique_ptr<network::SimpleURLLoader> url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       TRAFFIC_ANNOTATION_FOR_TESTS);
  base::RunLoop run_loop1;
  url_loader->DownloadHeadersOnly(
      safe_browsing_service_->GetURLLoaderFactory().get(),
      base::BindLambdaForTesting(
          [&](scoped_refptr<net::HttpResponseHeaders> headers) {
            run_loop1.Quit();
          }));
  run_loop1.Run();

  // Call ClearCookies() with a non-all-time time range, and verify that the
  // cookie is still set.
  base::RunLoop run_loop2;
  safe_browsing_service_->ClearCookies(
      net::CookieDeletionInfo::TimeRange(base::Time(), base::Time::Now()),
      base::BindLambdaForTesting([&]() { run_loop2.Quit(); }));
  run_loop2.Run();

  resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = server.GetURL("/echoheader?Cookie");
  url_loader = network::SimpleURLLoader::Create(std::move(resource_request),
                                                TRAFFIC_ANNOTATION_FOR_TESTS);
  base::RunLoop run_loop3;
  url_loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      safe_browsing_service_->GetURLLoaderFactory().get(),
      base::BindLambdaForTesting([&](std::optional<std::string> body) {
        EXPECT_NE(std::string::npos, body->find(cookie));
        run_loop3.Quit();
      }));
  run_loop3.Run();

  // Call ClearCookies() with a time range of all-time, and verify that the
  // cookie is no longer set.
  base::RunLoop run_loop4;
  safe_browsing_service_->ClearCookies(
      net::CookieDeletionInfo::TimeRange(base::Time(), base::Time::Max()),
      base::BindLambdaForTesting([&]() { run_loop4.Quit(); }));
  run_loop4.Run();

  resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = server.GetURL("/echoheader?Cookie");
  url_loader = network::SimpleURLLoader::Create(std::move(resource_request),
                                                TRAFFIC_ANNOTATION_FOR_TESTS);
  base::RunLoop run_loop5;
  url_loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      safe_browsing_service_->GetURLLoaderFactory().get(),
      base::BindLambdaForTesting([&](std::optional<std::string> body) {
        EXPECT_EQ(std::string::npos, body->find(cookie));
        run_loop5.Quit();
      }));
  run_loop5.Run();
}

// Verfies that http requests sent by SafeBrowsingServiceImpl's network context
// have a non-empty User-Agent header.
TEST_P(SafeBrowsingServiceTest, NonEmptyUserAgent) {
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  net::test_server::RegisterDefaultHandlers(&server);
  ASSERT_TRUE(server.Start());
  std::unique_ptr<network::ResourceRequest> resource_request =
      std::make_unique<network::ResourceRequest>();

  // Ask the server to echo the User-Agent header and verify that the echoed
  // value is non-empty.
  resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = server.GetURL("/echoheader?User-Agent");
  std::unique_ptr<network::SimpleURLLoader> url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       TRAFFIC_ANNOTATION_FOR_TESTS);
  base::RunLoop run_loop;
  url_loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      safe_browsing_service_->GetURLLoaderFactory().get(),
      base::BindLambdaForTesting([&](std::optional<std::string> body) {
        EXPECT_FALSE(body->empty());
        run_loop.Quit();
      }));
  run_loop.Run();
}

class SafeBrowsingServiceHashPrefixEnabledTest
    : public SafeBrowsingServiceTest {
 public:
  SafeBrowsingServiceHashPrefixEnabledTest()
      : SafeBrowsingServiceTest(/*enable_hash_prefix_realtime=*/true,
                                /*enable_suspicious_site_warnings=*/false) {}
};

// Verifies that Safe Browsing hash prefix metrics are correctly recorded and
// the performed check is correct when the hash prefix feature is enabled.
TEST_P(SafeBrowsingServiceHashPrefixEnabledTest, HashPrefixEnabled) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to ensure the Safe Browsing database has
  // finished initializing. Otherwise, HashRealTimeMechanism's initial local
  // allowlist check fails open while stores are still loading, skipping the
  // real-time lookup and incorrectly falling back to the local database.
  GURL safe_url(kSafePage);
  client.CheckUrl(safe_url);
  client.WaitForResult();

  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, true);

  base::HistogramTester histogram_tester;
  GURL url = GURL(kMalwarePage);
  SetUpVerdict(url, /*is_unsafe=*/true);
  client.CheckUrl(url);

  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_TRUE(client.url_is_unsafe());
  EXPECT_EQ(safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck::
                kHashRealTimeCheck,
            client.performed_check());
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.HPRT.Ineligible.IneligibleForSessionOrLocation",
      /*sample=*/false,
      /*expected_bucket_count=*/1);

  task_environment_.RunUntilIdle();
}

class SafeBrowsingServiceHashPrefixDisabledTest
    : public SafeBrowsingServiceTest {
 public:
  SafeBrowsingServiceHashPrefixDisabledTest()
      : SafeBrowsingServiceTest(/*enable_hash_prefix_realtime=*/false,
                                /*enable_suspicious_site_warnings=*/false) {}
};

// Verifies that Safe Browsing hash prefix metrics are correctly recorded and
// the performed check is correct when the hash prefix feature is disabled.
TEST_P(SafeBrowsingServiceHashPrefixDisabledTest, HashPrefixDisabled) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to ensure the Safe Browsing database has
  // finished initializing. Otherwise, HashRealTimeMechanism's initial local
  // allowlist check fails open while stores are still loading, skipping the
  // real-time lookup and incorrectly falling back to the local database.
  GURL safe_url(kSafePage);
  client.CheckUrl(safe_url);
  client.WaitForResult();

  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, true);

  base::HistogramTester histogram_tester;
  GURL url = GURL(kMalwarePage);
  SetUpVerdict(url, /*is_unsafe=*/true);
  client.CheckUrl(url);

  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
  EXPECT_EQ(safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck::
                kHashDatabaseCheck,
            client.performed_check());
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.HPRT.Ineligible.IneligibleForSessionOrLocation",
      /*sample=*/true,
      /*expected_bucket_count=*/1);

  task_environment_.RunUntilIdle();
}

class SafeBrowsingServiceSuspiciousSiteTest : public SafeBrowsingServiceTest {
 public:
  SafeBrowsingServiceSuspiciousSiteTest()
      : SafeBrowsingServiceTest(/*enable_hash_prefix_realtime=*/std::nullopt,
                                /*enable_suspicious_site_warnings=*/true) {}
};

// Tests that a real-time `WARN` verdict for `SOCIAL_ENGINEERING` allows the
// navigation to proceed while notifying `SafeBrowsingClient` of a suspicious
// site warning when Enhanced Safe Browsing and `kSuspiciousSiteWarnings` are
// enabled.
TEST_P(SafeBrowsingServiceSuspiciousSiteTest, RealTimeWarnableSuspiciousSite) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to ensure the Safe Browsing database has
  // finished initializing before caching real-time verdicts.
  GURL safe_url(kSafePage);
  client.CheckUrlWithAsyncChecker(safe_url);
  client.WaitForResult();

  pref_service_.SetBoolean(prefs::kSafeBrowsingEnhanced, true);

  GURL suspicious_url("https://suspicious.test/login.html");
  MarkUrlAsRealTimeSuspicious(suspicious_url);
  client.CheckUrlWithAsyncChecker(suspicious_url);
  EXPECT_TRUE(client.result_pending());
  client.WaitForResult();
  EXPECT_FALSE(client.result_pending());
  EXPECT_FALSE(client.url_is_unsafe());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return safe_browsing_client_->on_suspicious_site_warning_triggered_called();
  }));
  EXPECT_EQ(suspicious_url, safe_browsing_client_->last_suspicious_site_url());
}

// Verifies that Safe Browsing preference metrics are correctly recorded when
// Safe Browsing is disabled.
TEST_P(SafeBrowsingServiceTest, TestShouldCreateAsyncChecker) {
  TestUrlCheckerClient client(safe_browsing_service_.get(),
                              browser_state_.get(),
                              safe_browsing_client_.get());

  // Wait for an initial result to ensure the Safe Browsing database has
  // finished initializing. Otherwise, this test completes almost immediately
  // and tears down the fixture while background database initialization is
  // still in flight on a worker thread.
  GURL safe_url(kSafePage);
  client.CheckUrl(safe_url);
  client.WaitForResult();

  web_state_.SetBrowserState(browser_state_.get());
  EXPECT_TRUE(safe_browsing_service_->ShouldCreateAsyncChecker(
      &web_state_, safe_browsing_client_.get()));

  safe_browsing_client_->set_should_force_sync_real_time_url_checks(true);
  EXPECT_FALSE(safe_browsing_service_->ShouldCreateAsyncChecker(
      &web_state_, safe_browsing_client_.get()));

  safe_browsing_client_->set_should_force_sync_real_time_url_checks(false);

  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, false);
  pref_service_.SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, false);
  EXPECT_FALSE(safe_browsing_service_->ShouldCreateAsyncChecker(
      &web_state_, safe_browsing_client_.get()));

  safe_browsing_service_->ShutDown();
}

// Verifies that SafeBrowsingService stays enabled while at least one browser
// state remains, disables the database while keeping its network context and
// cookie store usable after the last browser state is destroyed, and
// transitions the database manager into its shutdown state on ShutDown().
TEST_P(SafeBrowsingServiceTest, OnBrowserStateDestroyedBeforeShutDown) {
  scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager> db_manager =
      safe_browsing_service_->GetDatabaseManager();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return db_manager->IsDatabaseReady(); }));

  auto second_prefs =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  safe_browsing::RegisterProfilePrefs(second_prefs->registry());
  second_prefs->SetBoolean(prefs::kSafeBrowsingEnabled, true);
  safe_browsing_service_->OnBrowserStateCreated(second_prefs.get(), nullptr);

  // Destroying one browser state keeps Safe Browsing enabled for the remaining
  // browser state.
  safe_browsing_service_->OnBrowserStateDestroyed(second_prefs.get());
  second_prefs.reset();
  EXPECT_TRUE(db_manager->IsDatabaseReady());

  // Destroying the last browser state disables the database (and iterates
  // `pref_change_registrars_`), while keeping the network context and cookie
  // store usable until ShutDown().
  safe_browsing_service_->OnBrowserStateDestroyed(&pref_service_);
  EXPECT_FALSE(db_manager->IsDatabaseReady());
  EXPECT_TRUE(safe_browsing_service_->GetNetworkContext());

  base::RunLoop clear_cookies_run_loop;
  safe_browsing_service_->ClearCookies(
      net::CookieDeletionInfo::TimeRange(base::Time(), base::Time::Max()),
      clear_cookies_run_loop.QuitClosure());
  clear_cookies_run_loop.Run();

  safe_browsing_service_->ShutDown();
  task_environment_.RunUntilIdle();

  // ShutDown() must still mark the database manager as shut down even though
  // Safe Browsing was already disabled.
  DummyDatabaseManagerClient dummy_client;
  db_manager->CancelCheck(&dummy_client);
}

// Verifies that OnBrowserStateDestroyed() is a safe no-op after ShutDown() and
// that ShutDown() detaches preference observers.
TEST_P(SafeBrowsingServiceTest, OnBrowserStateDestroyedAfterShutDown) {
  scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager> db_manager =
      safe_browsing_service_->GetDatabaseManager();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return db_manager->IsDatabaseReady(); }));

  safe_browsing_service_->ShutDown();
  EXPECT_FALSE(db_manager->IsDatabaseReady());

  // Pref changes and late browser-state teardown after ShutDown() must not
  // crash or re-enable Safe Browsing.
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, false);
  pref_service_.SetBoolean(prefs::kSafeBrowsingEnabled, true);
  safe_browsing_service_->OnBrowserStateDestroyed(&pref_service_);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(db_manager->IsDatabaseReady());
}

INSTANTIATE_TEST_SUITE_P(All, SafeBrowsingServiceTest, ::testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         SafeBrowsingServiceHashPrefixEnabledTest,
                         ::testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         SafeBrowsingServiceHashPrefixDisabledTest,
                         ::testing::Bool());
INSTANTIATE_TEST_SUITE_P(All,
                         SafeBrowsingServiceSuspiciousSiteTest,
                         ::testing::Bool());

using SafeBrowsingServiceInitializationTest = PlatformTest;

// Verifies that GetURLLoaderFactory() has a non-null return value when called
// immediately after initialization.
TEST_F(SafeBrowsingServiceInitializationTest, GetURLLoaderFactory) {
  web::WebTaskEnvironment task_environment;

  std::unique_ptr<web::FakeBrowserState> browser_state =
      std::make_unique<web::FakeBrowserState>();
  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> prefs =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  safe_browsing::RegisterProfilePrefs(prefs->registry());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<SafeBrowsingService> safe_browsing_service =
      base::MakeRefCounted<SafeBrowsingServiceImpl>();
  safe_browsing_service->Initialize(temp_dir.GetPath());
  safe_browsing_service->OnBrowserStateCreated(prefs.get(), nullptr);

  EXPECT_TRUE(safe_browsing_service->GetURLLoaderFactory());

  safe_browsing_service->ShutDown();
  task_environment.RunUntilIdle();
}

// Verifies that Safe Browsing preference metrics are correctly recorded when
// Safe Browsing is enabled but Enhanced Safe Browsing is not.
TEST_F(SafeBrowsingServiceInitializationTest,
       PreferenceMetricsStandardSafeBrowsing) {
  web::WebTaskEnvironment task_environment;

  std::unique_ptr<web::FakeBrowserState> browser_state =
      std::make_unique<web::FakeBrowserState>();
  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> prefs =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  safe_browsing::RegisterProfilePrefs(prefs->registry());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<SafeBrowsingService> safe_browsing_service =
      base::MakeRefCounted<SafeBrowsingServiceImpl>();
  prefs->SetBoolean(prefs::kSafeBrowsingEnabled, true);
  prefs->SetBoolean(prefs::kSafeBrowsingEnhanced, false);
  base::HistogramTester histogram_tester;
  safe_browsing_service->Initialize(temp_dir.GetPath());
  safe_browsing_service->OnBrowserStateCreated(prefs.get(), nullptr);
  histogram_tester.ExpectUniqueSample(
      safe_browsing::kSafeBrowsingEnabledHistogramName, /*sample=*/1,
      /*count=*/1);
  histogram_tester.ExpectUniqueSample("SafeBrowsing.Pref.Enhanced",
                                      /*sample=*/0, /*count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.Pref.Enhanced.RegularProfile",
      /*sample=*/0, /*count=*/1);

  safe_browsing_service->ShutDown();
  task_environment.RunUntilIdle();
}

// Verifies that Safe Browsing preference metrics are correctly recorded when
// Enhanced Safe Browsing is enabled.
TEST_F(SafeBrowsingServiceInitializationTest,
       PreferenceMetricsEnhancedSafeBrowsing) {
  web::WebTaskEnvironment task_environment;

  std::unique_ptr<web::FakeBrowserState> browser_state =
      std::make_unique<web::FakeBrowserState>();
  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> prefs =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  safe_browsing::RegisterProfilePrefs(prefs->registry());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<SafeBrowsingService> safe_browsing_service =
      base::MakeRefCounted<SafeBrowsingServiceImpl>();
  prefs->SetBoolean(prefs::kSafeBrowsingEnabled, true);
  prefs->SetBoolean(prefs::kSafeBrowsingEnhanced, true);
  base::HistogramTester histogram_tester;
  safe_browsing_service->Initialize(temp_dir.GetPath());
  safe_browsing_service->OnBrowserStateCreated(prefs.get(), nullptr);
  histogram_tester.ExpectUniqueSample(
      safe_browsing::kSafeBrowsingEnabledHistogramName, /*sample=*/1,
      /*count=*/1);
  histogram_tester.ExpectUniqueSample("SafeBrowsing.Pref.Enhanced",
                                      /*sample=*/1, /*count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.Pref.Enhanced.RegularProfile",
      /*sample=*/1, /*count=*/1);

  safe_browsing_service->ShutDown();
  task_environment.RunUntilIdle();
}

// Verifies that Safe Browsing preference metrics are correctly recorded when
// Safe Browsing is disabled.
TEST_F(SafeBrowsingServiceInitializationTest, PreferenceMetricsNoSafeBrowsing) {
  web::WebTaskEnvironment task_environment;

  std::unique_ptr<web::FakeBrowserState> browser_state =
      std::make_unique<web::FakeBrowserState>();
  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> prefs =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  safe_browsing::RegisterProfilePrefs(prefs->registry());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<SafeBrowsingService> safe_browsing_service =
      base::MakeRefCounted<SafeBrowsingServiceImpl>();
  prefs->SetBoolean(prefs::kSafeBrowsingEnabled, false);
  prefs->SetBoolean(prefs::kSafeBrowsingEnhanced, false);
  base::HistogramTester histogram_tester;
  safe_browsing_service->Initialize(temp_dir.GetPath());
  safe_browsing_service->OnBrowserStateCreated(prefs.get(), nullptr);
  histogram_tester.ExpectUniqueSample(
      safe_browsing::kSafeBrowsingEnabledHistogramName, /*sample=*/0,
      /*count=*/1);
  histogram_tester.ExpectUniqueSample("SafeBrowsing.Pref.Enhanced",
                                      /*sample=*/0, /*count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.Pref.Enhanced.RegularProfile",
      /*sample=*/0, /*count=*/1);

  safe_browsing_service->ShutDown();
  task_environment.RunUntilIdle();
}
