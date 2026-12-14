// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"

#include <algorithm>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/omnibox/geolocation_header_service_factory.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/cache_alias_search_prefetch_url_loader.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/field_trial_settings.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_browser_test_base.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/streaming_search_prefetch_url_loader.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/geolocation_header_service.h"
#include "components/omnibox/browser/geolocation_header_service_test_api.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/universal_optout/features.h"
#include "components/universal_optout/prefs.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/common/extension.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#endif
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "net/base/features.h"
#include "net/base/network_interfaces.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/url_request/redirect_info.h"
#include "services/device/public/cpp/test/scoped_geolocation_overrider.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/loader_constants.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/navigation/preloading_headers.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

using omnibox::mojom::NavigationPredictor;

namespace {

constexpr char kOmniboxSuggestPrefetchQuery[] = "porgs";
constexpr char kOmniboxSuggestNonPrefetchQuery[] = "puffins";
constexpr char kOmniboxErrorQuery[] = "502_on_prefetch";
constexpr char kOmniboxRedirectQuery[] = "302_on_prefetch";
constexpr char kOmniboxAlwaysRedirectQuery[] = "302_always";
constexpr char kLoadInSubframe[] = "/load_in_subframe";
constexpr char kClientHintsURL[] = "/accept_ch.html";
constexpr char kThrottleHeader[] = "porgs-header";
constexpr char kThrottleHeaderValue[] = "porgs-header-value";
constexpr char kServiceWorkerUrl[] = "/navigation_preload.js";

using UkmEntry = ukm::TestUkmRecorder::HumanReadableUkmEntry;
using ukm::builders::Preloading_Attempt;
using ukm::builders::Preloading_Prediction;
static const auto kMockElapsedTime =
    base::ScopedMockElapsedTimersForTest::kMockElapsedTime;

// Since the result can be set upon Mojo disconnection, we have to wait until
// it to be reported.
void CheckCorrectForwardingResultMetric(
    base::HistogramTester& histogram_tester,
    StreamingSearchPrefetchURLLoader::ForwardingResult result,
    int count) {
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Omnibox.SearchPreload.ForwardingResult.NotServedToPrerender",
               result) >= count;
  }));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPreload.ForwardingResult.NotServedToPrerender", result,
      count);
}

}  // namespace

// A delegate to cancel prefetch requests by setting |defer| to true.
class DeferringThrottle : public blink::URLLoaderThrottle {
 public:
  DeferringThrottle() = default;
  ~DeferringThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    *defer = true;
  }
};

class ThrottleAllContentBrowserClient : public ChromeContentBrowserClient {
 public:
  ThrottleAllContentBrowserClient() = default;
  ~ThrottleAllContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<DeferringThrottle>());
    return throttles;
  }
};

// A delegate to cancel prefetch requests by calling cancel on |delegate_|.
class CancellingThrottle : public blink::URLLoaderThrottle {
 public:
  CancellingThrottle() = default;
  ~CancellingThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    delegate_->CancelWithError(net::ERR_ABORTED);
  }
};

class CancelAllContentBrowserClient : public ChromeContentBrowserClient {
 public:
  CancelAllContentBrowserClient() = default;
  ~CancelAllContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<CancellingThrottle>());
    return throttles;
  }
};

// A delegate to add a custom header to prefetches.
class AddHeaderModifyingThrottle : public blink::URLLoaderThrottle {
 public:
  AddHeaderModifyingThrottle() = default;
  ~AddHeaderModifyingThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    request->headers.SetHeader(kThrottleHeader, kThrottleHeaderValue);
  }
};

class AddHeaderContentBrowserClient : public ChromeContentBrowserClient {
 public:
  AddHeaderContentBrowserClient() = default;
  ~AddHeaderContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<AddHeaderModifyingThrottle>());
    return throttles;
  }
};

// A delegate to add a custom header to prefetches.
class AddQueryParamModifyingThrottle : public blink::URLLoaderThrottle {
 public:
  AddQueryParamModifyingThrottle() = default;
  ~AddQueryParamModifyingThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    request->url =
        net::AppendOrReplaceQueryParameter(request->url, "fakeparam", "0");
  }
};

class AddQueryParamContentBrowserClient : public ChromeContentBrowserClient {
 public:
  AddQueryParamContentBrowserClient() = default;
  ~AddQueryParamContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<AddQueryParamModifyingThrottle>());
    return throttles;
  }
};

// A delegate to add a custom header to prefetches.
class ChangeQueryModifyingThrottle : public blink::URLLoaderThrottle {
 public:
  ChangeQueryModifyingThrottle() = default;
  ~ChangeQueryModifyingThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    request->url =
        net::AppendOrReplaceQueryParameter(request->url, "q", "modifiedsearch");
  }
};

class ChangeQueryContentBrowserClient : public ChromeContentBrowserClient {
 public:
  ChangeQueryContentBrowserClient() = default;
  ~ChangeQueryContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<ChangeQueryModifyingThrottle>());
    return throttles;
  }
};

content::PreloadingFailureReason ToPreloadingFailureReason(
    SearchPrefetchServingReason reason) {
  return static_cast<content::PreloadingFailureReason>(
      static_cast<int>(reason) +
      static_cast<int>(content::PreloadingFailureReason::
                           kPreloadingFailureReasonContentEnd));
}

class SearchPrefetchWithoutPrefetchingBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchWithoutPrefetchingBrowserTest() {
    feature_list_.InitWithFeatures({}, {kSearchPrefetchServicePrefetching});
  }

  void SetUpOnMainThread() override {
    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();
    // Initialize PreloadingAttempt for the test suite.
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    attempt_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kDefaultSearchEngine);
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

  const content::test::PreloadingAttemptUkmEntryBuilder&
  attempt_entry_builder() {
    return *attempt_entry_builder_;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      attempt_entry_builder_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchWithoutPrefetchingBrowserTest,
                       NoFetchWhenPrefetchDisabled) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);

  EXPECT_FALSE(prefetch_status.has_value());

  // Navigate to flush metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    // Check that we don't store any preloading attempts in case prefetch is
    // disabled.
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 0u);
  }
}

class SearchPrefetchHoldbackBrowserTest : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchHoldbackBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kSearchPrefetchServicePrefetching, {{"prefetch_holdback", "true"}}}},
        {});
  }

  void SetUpOnMainThread() override {
    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();
    // Initialize PreloadingAttempt for the test suite.
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    attempt_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kDefaultSearchEngine);
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

  const content::test::PreloadingAttemptUkmEntryBuilder&
  attempt_entry_builder() {
    return *attempt_entry_builder_;
  }

 private:
  base::ScopedMockElapsedTimersForTest scoped_test_timer_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      attempt_entry_builder_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchHoldbackBrowserTest,
                       NoFetchInPrefetchHoldback) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);

  EXPECT_FALSE(prefetch_status.has_value());

  // Navigate to flush metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    // Check that we store one entry corresponding to the preloading attempt
    // for prefetch.
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Check that PreloadingHoldbackStatus is set to kHoldback as
    // prefetch_holdback is set.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kHoldback,
            content::PreloadingTriggeringOutcome::kUnspecified,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

// General test for standard behavior.  The interface bool represents whether
// the response can be served before headers.
class SearchPrefetchServiceEnabledBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchServiceEnabledBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"}}},
        {features::kPreloadingRespectUserAgentOverride, {}},
        {features::kRespectUserAgentOverrideInSearchPrefetch, {}}};
    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  void SetUpOnMainThread() override {
    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();
    // Initialize PreloadingAttempt builder for the test suite.
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    attempt_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kDefaultSearchEngine);
  }

  void AddCacheEntry(const GURL& search_url, const GURL& prefetch_url) {
    GetSearchPrefetchService().AddCacheEntry(search_url, prefetch_url);
  }

  size_t GetCacheEntriesSize() {
    return GetSearchPrefetchService().prefetch_cache_.size();
  }

  void ClearCache() { GetSearchPrefetchService().prefetch_cache_.clear(); }

  SearchPrefetchService& GetSearchPrefetchService() {
    return *SearchPrefetchServiceFactory::GetForProfile(
        browser()->GetProfile());
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

  const content::test::PreloadingAttemptUkmEntryBuilder&
  attempt_entry_builder() {
    return *attempt_entry_builder_;
  }

 private:
  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  base::ScopedMockElapsedTimersForTest scoped_test_timer_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      attempt_entry_builder_;
};

class SearchPrefetchXGeoDisabledBrowserTest
    : public SearchPrefetchServiceEnabledBrowserTest {
 public:
  SearchPrefetchXGeoDisabledBrowserTest() {
    xgeo_feature_list_.InitAndDisableFeature(omnibox::kPlatformAgnosticXGeo);
  }

 private:
  base::test::ScopedFeatureList xgeo_feature_list_;
};

// Verifies that when the kPlatformAgnosticXGeo flag is disabled, Desktop
// clients do not attach the X-Geo header to prefetch requests (while Android
// clients continue to do so via legacy logic).
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoDisabledBrowserTest,
                       PrefetchSendsXGeoHeader_FlagDisabled) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  // Grant geolocation permission to the DSE origin.
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  settings_map->SetPermissionSettingDefaultScope(
      prefetch_url, prefetch_url, ContentSettingsType::GEOLOCATION,
      CONTENT_SETTING_ALLOW);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_EQ(1u, search_server_requests().size());
  auto headers = search_server_requests()[0].headers;
#if BUILDFLAG(IS_ANDROID)
  ASSERT_TRUE(headers.contains("X-Geo"));
#else
  ASSERT_FALSE(headers.contains("X-Geo"));
#endif
}

class SearchPrefetchXGeoEnabledBrowserTest
    : public SearchPrefetchServiceEnabledBrowserTest {
 public:
  SearchPrefetchXGeoEnabledBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {omnibox::kPlatformAgnosticXGeo, {}},
        {kSearchNavigationPrefetch, {{"allow_incognito", "true"}}}};
    xgeo_feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  void SetUpInProcessBrowserTestFixture() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
    SearchPrefetchServiceEnabledBrowserTest::SetUpInProcessBrowserTestFixture();
  }

  void SetDefaultGeolocationPolicy(int setting_value) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kDefaultGeolocationSetting,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(setting_value),
                 nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  void RunDefaultGeolocationPolicyTest(int policy_setting, bool expect_header) {
    base::HistogramTester histogram_tester;
    auto* search_prefetch_service =
        SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
    EXPECT_TRUE(search_prefetch_service);

    std::string search_terms = "prefetch_content";

    GURL prefetch_url = GetSearchServerQueryURL(search_terms);
    GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

    // Setup: Mock location.
    device::ScopedGeolocationOverrider geolocation_overrider(20.3, 155.8);

    // Clear site-specific exception so the default setting applies.
    HostContentSettingsMap* settings_map =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
    settings_map->SetContentSettingDefaultScope(
        prefetch_url, prefetch_url, ContentSettingsType::GEOLOCATION,
        CONTENT_SETTING_DEFAULT);

    // Set user default content setting to an intentionally conflicting value
    // (e.g. ALLOW if policy is BLOCK/ASK, BLOCK if policy is ALLOW) to verify
    // that the enterprise policy takes precedence over the user setting.
    ContentSetting conflicting_user_setting = (policy_setting == 1 /* Allow */)
                                                  ? CONTENT_SETTING_BLOCK
                                                  : CONTENT_SETTING_ALLOW;
    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           conflicting_user_setting);

    SetDefaultGeolocationPolicy(policy_setting);

    if (expect_header) {
      GeolocationHeaderService* geo_service =
          GeolocationHeaderServiceFactory::GetForProfile(
              browser()->GetProfile());
      ASSERT_TRUE(geo_service);
      geo_service->PrimeLocation();
      EXPECT_TRUE(base::test::RunUntil(
          [&]() { return geo_service->HasCachedLocation(); }));
    }

    EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                          GetWebContents()));

    WaitUntilStatusChangesTo(canonical_search_url,
                             SearchPrefetchStatus::kComplete);

    EXPECT_EQ(1u, search_server_requests().size());
    auto headers = search_server_requests()[0].headers;
    EXPECT_EQ(headers.contains("X-Geo"), expect_header);
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  base::test::ScopedFeatureList xgeo_feature_list_;
};

// Verifies that when the kPlatformAgnosticXGeo flag is enabled and geolocation
// permissions are granted, valid cached coordinates are synchronously attached
// as an X-Geo header to prefetch requests.
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoEnabledBrowserTest,

                       PrefetchSendsXGeoHeader_FlagEnabled) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  // Setup: Mock location.
  double kTestLat = 20.3;
  double kTestLong = 155.8;
  device::ScopedGeolocationOverrider geolocation_overrider(kTestLat, kTestLong);

  // Grant geolocation permission to the DSE origin.
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  settings_map->SetPermissionSettingDefaultScope(
      prefetch_url, prefetch_url, ContentSettingsType::GEOLOCATION,
      CONTENT_SETTING_ALLOW);

  // Prime location and wait for cache.
  GeolocationHeaderService* geo_service =
      GeolocationHeaderServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(geo_service);
  geo_service->PrimeLocation();
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return geo_service->HasCachedLocation(); }));

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_EQ(1u, search_server_requests().size());
  auto headers = search_server_requests()[0].headers;
  ASSERT_TRUE(headers.contains("X-Geo"));
}

// Ensures that prefetch requests drop the X-Geo header entirely if the user
// explicitly blocked geolocation capabilities for the default search engine
// origin.
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoEnabledBrowserTest,
                       PrefetchNoXGeoHeader_PermissionDenied) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  // Setup: Mock location.
  double kTestLat = 20.3;
  double kTestLong = 155.8;
  device::ScopedGeolocationOverrider geolocation_overrider(kTestLat, kTestLong);

  // Deny geolocation permission to the DSE origin.
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  settings_map->SetPermissionSettingDefaultScope(
      prefetch_url, prefetch_url, ContentSettingsType::GEOLOCATION,
      CONTENT_SETTING_BLOCK);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_EQ(1u, search_server_requests().size());
  auto headers = search_server_requests()[0].headers;
  ASSERT_FALSE(headers.contains("X-Geo"));
}

// Ensures that prefetch requests drop the X-Geo header if
// DefaultGeolocationSetting policy is set to 2 (BLOCK).
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoEnabledBrowserTest,
                       PrefetchNoXGeoHeader_DefaultGeolocationPolicyBlocked) {
  RunDefaultGeolocationPolicyTest(2 /* Block */,
                                  /*expect_header=*/false);
}

// Ensures that prefetch requests attach the X-Geo header if
// DefaultGeolocationSetting policy is set to 1 (ALLOW) without requiring
// origin-specific rules.
IN_PROC_BROWSER_TEST_F(
    SearchPrefetchXGeoEnabledBrowserTest,
    PrefetchSendsXGeoHeader_DefaultGeolocationPolicyAllowed) {
  RunDefaultGeolocationPolicyTest(1 /* Allow */,
                                  /*expect_header=*/true);
}

// Ensures that prefetch requests drop the X-Geo header if
// DefaultGeolocationSetting policy is set to 3 (ASK) without origin-specific
// rules.
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoEnabledBrowserTest,
                       PrefetchNoXGeoHeader_DefaultGeolocationPolicyAsk) {
  RunDefaultGeolocationPolicyTest(3 /* Ask */,
                                  /*expect_header=*/false);
}

// Validates that private browsing contexts (Incognito) suppress position state
// dissemination, omitting the X-Geo header from prefetch payloads.
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoEnabledBrowserTest,
                       PrefetchNoXGeoHeader_Incognito) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  auto* search_prefetch_service = SearchPrefetchServiceFactory::GetForProfile(
      incognito_browser->GetProfile());
  EXPECT_TRUE(search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  // Grant geolocation permission to the DSE origin in original profile.
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  settings_map->SetPermissionSettingDefaultScope(
      prefetch_url, prefetch_url, ContentSettingsType::GEOLOCATION,
      CONTENT_SETTING_ALLOW);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(
      prefetch_url,
      incognito_browser->GetTabStripModel()->GetActiveWebContents()));

  // Custom wait loop for Incognito service.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return search_prefetch_service->GetSearchPrefetchStatusForTesting(
               canonical_search_url) == SearchPrefetchStatus::kComplete;
  }));

  EXPECT_EQ(1u, search_server_requests().size());
  auto headers = search_server_requests()[0].headers;
  ASSERT_FALSE(headers.contains("X-Geo"));
}

// Confirms that if no fresh position fix exists within the cache constraints,
// the prefetch request refrains from transmitting expired data via the X-Geo
// header.
IN_PROC_BROWSER_TEST_F(SearchPrefetchXGeoEnabledBrowserTest,
                       PrefetchNoXGeoHeader_StaleLocation) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  // Setup: Mock location.
  double kTestLat = 20.3;
  double kTestLong = 155.8;
  device::ScopedGeolocationOverrider geolocation_overrider(kTestLat, kTestLong);

  // Grant geolocation permission to the DSE origin.
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  settings_map->SetPermissionSettingDefaultScope(
      prefetch_url, prefetch_url, ContentSettingsType::GEOLOCATION,
      CONTENT_SETTING_ALLOW);

  // Prime location and wait for cache.
  GeolocationHeaderService* geo_service =
      GeolocationHeaderServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(geo_service);
  geo_service->PrimeLocation();
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return geo_service->HasCachedLocation(); }));

  // Set stale location age.
  GeolocationHeaderServiceTestApi(geo_service).SetLocationAge(base::Hours(25));

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_EQ(1u, search_server_requests().size());
  auto headers = search_server_requests()[0].headers;
  ASSERT_FALSE(headers.contains("X-Geo"));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       BasicPrefetchFunctionality) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 1);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_EQ(1u, search_server_requests().size());
  EXPECT_NE(std::string::npos,
            search_server_requests()[0].GetURL().spec().find(search_terms));
  auto headers = search_server_requests()[0].headers;
  ASSERT_TRUE(headers.contains("Accept"));
  EXPECT_TRUE(headers["Accept"].contains("text/html"));
  EXPECT_EQ(1u, search_server_request_count());
  EXPECT_EQ(1u, search_server_prefetch_request_count());
  // Make sure we don't get client hints headers by default.
  EXPECT_FALSE(headers.contains("viewport-width"));
  EXPECT_TRUE(headers.contains("User-Agent"));
  ASSERT_TRUE(headers.contains("Upgrade-Insecure-Requests"));
  EXPECT_TRUE(headers["Upgrade-Insecure-Requests"].contains("1"));
  EXPECT_FALSE(headers.contains(blink::kDoNotTrackHeader));
  EXPECT_FALSE(headers.contains(blink::kGlobalPrivacyControlHeader));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  // Navigate to a different URL other than the prefetch URL to flush the
  // metrics.
  GURL navigated_url = GetSearchServerQueryURL("newpage");
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), navigated_url));
  {
    // Check that we store one entry corresponding to the preloading attempt
    // for prefetch.
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Since we navigated to a different URL, prefetch attempt should record
    // kReady status and `is_accurate_triggering` should be false.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kReady,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/kMockElapsedTime),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

class SearchPrefetchPrivacyHeadersEnabledBrowserTest
    : public SearchPrefetchServiceEnabledBrowserTest {
 public:
  SearchPrefetchPrivacyHeadersEnabledBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {universal_optout::features::kUniversalOptOutSettings,
         blink::features::kGlobalPrivacyControlApi},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchPrivacyHeadersEnabledBrowserTest,
                       PrefetchSendsSecGpcHeaderWhenEnabled) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kEnableDoNotTrack,
                                                  true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  std::string search_terms = "prefetch_gpc_header";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  ASSERT_EQ(1u, search_server_requests().size());
  const auto& headers = search_server_requests()[0].headers;
  ASSERT_TRUE(headers.contains(blink::kDoNotTrackHeader));
  EXPECT_EQ("1", headers.at(blink::kDoNotTrackHeader));
  ASSERT_TRUE(headers.contains(blink::kGlobalPrivacyControlHeader));
  EXPECT_EQ("1", headers.at(blink::kGlobalPrivacyControlHeader));
}

class SearchPrefetchPrivacyHeadersDisabledBrowserTest
    : public SearchPrefetchServiceEnabledBrowserTest {
 public:
  SearchPrefetchPrivacyHeadersDisabledBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {universal_optout::features::kUniversalOptOutSettings,
         blink::features::kGlobalPrivacyControlApi},
        /*disabled_features=*/{features::kPrefetchPrivacyHeaders});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchPrivacyHeadersDisabledBrowserTest,
                       PrefetchOmitsSecGpcHeaderWhenKillswitchDisabled) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kEnableDoNotTrack,
                                                  true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  std::string search_terms = "prefetch_gpc_header_disabled";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  ASSERT_EQ(1u, search_server_requests().size());
  const auto& headers = search_server_requests()[0].headers;
  EXPECT_FALSE(headers.contains(blink::kDoNotTrackHeader));
  EXPECT_FALSE(headers.contains(blink::kGlobalPrivacyControlHeader));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchThrottled) {
  base::HistogramTester histogram_tester;
  ThrottleAllContentBrowserClient browser_client;
  auto* old_client = content::SetBrowserClientForTesting(&browser_client);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kThrottled, 1);
  EXPECT_FALSE(prefetch_status.has_value());
  content::SetBrowserClientForTesting(old_client);

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Check that TriggeringOutcome should be set to kFailure in case of
    // Throttles.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchCancelledByThrottle) {
  CancelAllContentBrowserClient browser_client;
  base::HistogramTester histogram_tester;
  auto* old_client = content::SetBrowserClientForTesting(&browser_client);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kThrottled, 1);
  EXPECT_FALSE(prefetch_status.has_value());
  content::SetBrowserClientForTesting(old_client);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchThrottleAddsHeader) {
  AddHeaderContentBrowserClient browser_client;
  auto* old_client = content::SetBrowserClientForTesting(&browser_client);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  auto headers = search_server_requests()[0].headers;
  EXPECT_EQ(1u, search_server_requests().size());
  ASSERT_TRUE(headers.contains(kThrottleHeader));
  EXPECT_TRUE(headers[kThrottleHeader].contains(kThrottleHeaderValue));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());
  content::SetBrowserClientForTesting(old_client);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       QueryParamAddedInThrottle) {
  AddQueryParamContentBrowserClient browser_client;
  auto* old_client = content::SetBrowserClientForTesting(&browser_client);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());
  content::SetBrowserClientForTesting(old_client);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ChangeQueryCancelsPrefetch) {
  ChangeQueryContentBrowserClient browser_client;
  base::HistogramTester histogram_tester;
  auto* old_client = content::SetBrowserClientForTesting(&browser_client);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kThrottled, 1);
  EXPECT_FALSE(prefetch_status.has_value());
  content::SetBrowserClientForTesting(old_client);
}

class HeaderObserverContentBrowserClient : public ChromeContentBrowserClient {
 public:
  HeaderObserverContentBrowserClient() = default;
  ~HeaderObserverContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override;

  bool had_raw_request_info() { return had_raw_request_info_; }

  void set_had_raw_request_info(bool had_raw_request_info) {
    had_raw_request_info_ = had_raw_request_info;
  }

 private:
  bool had_raw_request_info_ = false;
};

std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
HeaderObserverContentBrowserClient::CreateURLLoaderThrottles(
    const network::ResourceRequest& request,
    content::BrowserContext* browser_context,
    const base::RepeatingCallback<content::WebContents*()>& wc_getter,
    content::NavigationUIData* navigation_ui_data,
    content::FrameTreeNodeId frame_tree_node_id,
    std::optional<int64_t> navigation_id) {
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles =
      ChromeContentBrowserClient::CreateURLLoaderThrottles(
          request, browser_context, wc_getter, navigation_ui_data,
          frame_tree_node_id, navigation_id);
  return throttles;
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       HeadersNotReportedFromNetwork) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  HeaderObserverContentBrowserClient browser_client;
  auto* old_client = content::SetBrowserClientForTesting(&browser_client);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  EXPECT_FALSE(browser_client.had_raw_request_info());
  content::SetBrowserClientForTesting(old_client);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchRateLimiting) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  GURL prefetch_url_1 = GetSearchServerQueryURL("prefetch_1");
  GURL canonical_search_url_1 = GetCanonicalSearchURL(prefetch_url_1);

  GURL prefetch_url_2 = GetSearchServerQueryURL("prefetch_2");
  GURL canonical_search_url_2 = GetCanonicalSearchURL(prefetch_url_2);

  GURL prefetch_url_3 = GetSearchServerQueryURL("prefetch_3");
  GURL canonical_search_url_3 = GetCanonicalSearchURL(prefetch_url_3);

  GURL prefetch_url_4 = GetSearchServerQueryURL("prefetch_4");
  GURL canonical_search_url_4 = GetCanonicalSearchURL(prefetch_url_4);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url_1,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 1);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url_2,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 2);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url_3,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 3);
  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url_4,
                                                         GetWebContents()));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kMaxAttemptsReached, 1);

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url_1);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url_2);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url_3);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url_4);
  EXPECT_FALSE(prefetch_status.has_value());

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL("prefetch_1")));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());

    // Four attempts should be recorded for Prefetch.
    EXPECT_EQ(attempt_ukm_entries.size(), 4u);

    // Since we only allow maximum three prefetches happen at once, the fourth
    // prefetch should be marked as Failure.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/
            kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kReady,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kReady,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       BasicClientHintsFunctionality) {
  // Fetch a response that will set client hints on future requests.
  GURL client_hints = GetSearchServerQueryURLWithNoQuery(kClientHintsURL);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), client_hints));

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_EQ(1u, search_server_requests().size());
  EXPECT_NE(std::string::npos,
            search_server_requests()[0].GetURL().spec().find(search_terms));
  auto headers = search_server_requests()[0].headers;

  // Make sure we can get client hints headers.
  EXPECT_TRUE(headers.contains("viewport-width"));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       502PrefetchFunctionality) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = kOmniboxErrorQuery;

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kRequestFailed);

  EXPECT_EQ(1u, search_server_requests().size());
  EXPECT_NE(std::string::npos,
            search_server_requests()[0].GetURL().spec().find(search_terms));
  EXPECT_EQ(1u, search_server_request_count());
  EXPECT_EQ(1u, search_server_prefetch_request_count());

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kRequestFailed, prefetch_status.value());

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Check that TriggeringOutcome should be marked as kFailure in case of
    // RequestFailed.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            ToPreloadingFailureReason(
                SearchPrefetchServingReason::kRequestFailed),
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       FetchSameTermsOnlyOnce) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 1);

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kAttemptedQueryRecently, 1);

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 2u);

    // Check that TriggeringOutcome should be marked as duplicate for the second
    // attempt to the same url.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kDuplicate,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest, BadURL) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_path = "/bad_path";

  GURL prefetch_url = GetSearchServerQueryURLWithNoQuery(search_path);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kNotDefaultSearchWithTerms, 1);

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Check that we set PreloadingEligibility to kNoSearchTerms when no search
    // terms were present.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            ToPreloadingEligibility(
                ChromePreloadingEligibility::kNoSearchTerms),
            content::PreloadingHoldbackStatus::kUnspecified,
            content::PreloadingTriggeringOutcome::kUnspecified,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PreloadDisabled) {
  base::HistogramTester histogram_tester;
  prefetch::SetPreloadPagesState(browser()->GetProfile()->GetPrefs(),
                                 prefetch::PreloadPagesState::kNoPreloading);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchDisabled, 1);

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Check that we set the eligibility reason to kPreloadingDisabled when
    // preload is disabled.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kPreloadingDisabled,
            content::PreloadingHoldbackStatus::kUnspecified,
            content::PreloadingTriggeringOutcome::kUnspecified,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       BasicPrefetchServed) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 1);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.TakePrefetchResponseFromMemoryCache."
      "ResourceResponseReceived",
      true, 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 1);
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);

  content::RenderFrameHost* frame = GetWebContents()->GetPrimaryMainFrame();
  EXPECT_EQ(
      "navigational-prefetch",
      content::EvalJs(
          frame, "performance.getEntriesByType('navigation')[0].deliveryType"));

  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Prerender should succeed and should be used for the next navigation.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

enum class NVSDiskCacheEnabled {
  kDisableAll = 0,
  kEnableHttpCacheNoVarySearchOnly = 1,
  kEnableSearchPrefetchWithNoVarySearchDiskCache = 2,
};
// Tests used for integrating to No-Vary-Search Disk Cache.
class SearchPrefetchServiceEnabledWithNVSBrowserTest
    : public testing::WithParamInterface<NVSDiskCacheEnabled>,
      public SearchPrefetchServiceEnabledBrowserTest {
 public:
  SearchPrefetchServiceEnabledWithNVSBrowserTest() {
    switch (GetParam()) {
      case NVSDiskCacheEnabled::kDisableAll:
        feature_list_.InitWithFeatures(
            /*enabled_features=*/{},
            {net::features::kHttpCacheNoVarySearch,
             kSearchPrefetchWithNoVarySearchDiskCache});
        break;
      case NVSDiskCacheEnabled::kEnableHttpCacheNoVarySearchOnly:
        feature_list_.InitWithFeaturesAndParameters(
            {
                {net::features::kHttpCacheNoVarySearch, {{"max_entries", "1"}}},
            },
            {kSearchPrefetchWithNoVarySearchDiskCache});
        break;
      case NVSDiskCacheEnabled::kEnableSearchPrefetchWithNoVarySearchDiskCache:
        feature_list_.InitWithFeaturesAndParameters(
            {{net::features::kHttpCacheNoVarySearch, {{"max_entries", "1"}}},
             {kSearchPrefetchWithNoVarySearchDiskCache, {}}},
            /*disabled_features=*/{});
        break;
    }
  }
  void SetUpOnMainThread() override {
    // Disable back/forward cache to ensure that it doesn't get preserved in the
    // back/forward cache.
    content::DisableBackForwardCacheForTesting(
        GetWebContents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

    SearchPrefetchServiceEnabledBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SearchPrefetchServiceEnabledWithNVSBrowserTest,
    testing::ValuesIn(
        {NVSDiskCacheEnabled::kDisableAll,
         NVSDiskCacheEnabled::kEnableHttpCacheNoVarySearchOnly,
         NVSDiskCacheEnabled::kEnableSearchPrefetchWithNoVarySearchDiskCache}));

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       BackPrefetchServed) {
  // This test prefetches and serves two SRP responses. It then navigates back
  // then forward, the back navigation should not be cached, due to cache limit
  // size of 1, the second navigation should be cached.

  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  // The prefetch should be served, and only 1 request should be issued.
  EXPECT_EQ(1u, search_server_requests().size());
  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 1);
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);
  if (IsNoVarySearchDiskCacheEnabled()) {
    content::FetchHistogramsFromChildProcesses();
    metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
    histogram_tester.ExpectBucketCount(
        "HttpCache.NoVarySearch.HeaderParseResult", 0, 1);
  }

  search_terms = "prefetch_content_2";
  auto [prefetch_url_2, search_url_2] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url_2 = GetCanonicalSearchURL(prefetch_url_2);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url_2,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url_2,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url_2));

  // The prefetch should be served, and only 1 request (now the second total
  // request) should be issued.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 2);

  content::TestNavigationObserver back_load_observer(GetWebContents());
  GetWebContents()->GetController().GoBack();
  back_load_observer.Wait();

  // There should not be a cached prefetch request, so there should be a network
  // request.
  EXPECT_EQ(3u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 2);

  content::TestNavigationObserver forward_load_observer(GetWebContents());
  GetWebContents()->GetController().GoForward();
  forward_load_observer.Wait();

  // There should be a cached prefetch request, so there should not be a new
  // network request.
  EXPECT_EQ(3u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 3);
}

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       BackPrefetchServedRefParam) {
  // This test prefetches and serves two SRP responses. It then navigates back
  // then forward, the back navigation should not be cached, due to cache limit
  // size of 1, the second navigation should be cached.

  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  // Add a ref param onto the page before navigating away.
  std::string script = R"(
    const url = new URL(document.URL);
    url.hash = "blah";
    history.replaceState(null, "", url.toString());
  )";

  content::RenderFrameHost* frame = GetWebContents()->GetPrimaryMainFrame();
  EXPECT_TRUE(content::ExecJs(frame, script));

  // The prefetch should be served, and only 1 request should be issued.
  EXPECT_EQ(1u, search_server_requests().size());
  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 1);
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);

  search_terms = "prefetch_content_2";
  auto [prefetch_url_2, search_url_2] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url_2 = GetCanonicalSearchURL(prefetch_url_2);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url_2,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url_2,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url_2));

  // The prefetch should be served, and only 1 request (now the second total
  // request) should be issued.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 2);

  content::TestNavigationObserver back_load_observer(GetWebContents());
  GetWebContents()->GetController().GoBack();
  back_load_observer.Wait();

  // There should not be a cached prefetch request, so there should be a network
  // request.
  EXPECT_EQ(3u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 2);

  content::TestNavigationObserver forward_load_observer(GetWebContents());
  GetWebContents()->GetController().GoForward();
  forward_load_observer.Wait();

  // There should be a cached prefetch request, so there should not be a new
  // network request.
  EXPECT_EQ(3u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 3);
}

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       BackPrefetchServedAfterPrefs) {
  // This test prefetches and serves two SRP responses. It then navigates back
  // then forward, the back navigation should not be cached, due to cache limit
  // size of 1, the second navigation should be cached.

  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // The prefetch should be served, and only 1 request should be issued.
  EXPECT_EQ(1u, search_server_requests().size());
  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  search_terms = "prefetch_content_2";
  prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // The prefetch should be served, and only 1 request (now the second total
  // request) should be issued.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  content::TestNavigationObserver back_load_observer(GetWebContents());
  GetWebContents()->GetController().GoBack();
  back_load_observer.Wait();

  // There should not be a cached prefetch request, so there should be a network
  // request.
  EXPECT_EQ(3u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));

  // Reload the map from prefs.
  EXPECT_FALSE(search_prefetch_service->LoadFromPrefsForTesting());

  content::TestNavigationObserver forward_load_observer(GetWebContents());
  GetWebContents()->GetController().GoForward();
  forward_load_observer.Wait();

  // There should be a cached prefetch request, so there should not be a new
  // network request.
  EXPECT_EQ(3u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
}

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       BackPrefetchServedAfterPrefsNoOverflow) {
  // This test prefetches and serves two SRP responses. It then navigates back
  // then forward, the back navigation should not be cached, due to cache limit
  // size of 1, the second navigation should be cached.

  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // The prefetch should be served, and only 1 request should be issued.
  EXPECT_EQ(1u, search_server_requests().size());
  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  search_terms = "prefetch_content_2";
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // No prefetch request started, and only 1 request (now the second total
  // request) should be issued.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));

  // Reload the map from prefs.
  EXPECT_FALSE(search_prefetch_service->LoadFromPrefsForTesting());

  content::TestNavigationObserver back_load_observer(GetWebContents());
  GetWebContents()->GetController().GoBack();
  back_load_observer.Wait();

  // There should be a cached prefetch request, so there should not be a new
  // network request.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
}

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       EvictedCacheFallsback) {
  // This test prefetches and serves a SRP responses. It then navigates to a
  // different URL. Then it clears cache as if it was evicted. Then it navigates
  // back to the prefetched SRP. As a result, the back forward cache should
  // attempt to use the prefetch, but fall back to network on the original URL.

  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // The prefetch should be served, and only 1 request should be issued.
  ASSERT_EQ(1u, search_server_requests().size());
  EXPECT_TRUE(search_server_requests()[0].GetURL().spec().contains("pf=cs"));
  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL("search")));

  // The prefetch should be served, and only 1 request (now the second total
  // request) should be issued.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));

  // Clearing cache should cause the back forward loader to fail over to the
  // regular URL.
  base::RunLoop run_loop;
  browser()
      ->GetProfile()
      ->GetDefaultStoragePartition()
      ->GetNetworkContext()
      ->ClearHttpCache(base::Time(), base::Time(), nullptr,
                       run_loop.QuitClosure());
  run_loop.Run();

  content::TestNavigationObserver back_load_observer(GetWebContents());
  GetWebContents()->GetController().GoBack();
  back_load_observer.Wait();

  // There should not be a cached prefetch request, so there should be a network
  // request.
  ASSERT_EQ(3u, search_server_requests().size());
  EXPECT_FALSE(search_server_requests()[2].GetURL().spec().contains("pf=cs"));
  inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.CacheAliasFallbackReason",
      CacheAliasSearchPrefetchURLLoader::FallbackReason::kErrorOnComplete, 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.CacheAliasOnCompleteNetError", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.CacheAliasElapsedTimeToFallback", 1);
}

// Test LoadFromPrefs() when "cache_size" of kSearchPrefetchServicePrefetching
// is modified. The function should load at most N entries specified by the
// parameter regardless of the number of the entries actually stored in the
// prefs.
IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       SearchPrefetchMaxCacheEntries) {
  if (IsNoVarySearchDiskCacheEnabled()) {
    GTEST_SKIP();
  }
  // Set the max cache size to 5.
  SetSearchPrefetchMaxCacheEntriesForTesting(5);
  ASSERT_EQ(5u, SearchPrefetchMaxCacheEntries());

  // Prepare 10 search/prefetch URL pairs.
  std::vector<std::pair<GURL, GURL>> search_and_prefetch_urls;
  std::string search_terms = "prefetch_content";
  for (int i = 0; i < 10; ++i) {
    GURL prefetch_url = GetSearchServerQueryURL(
        search_terms + base::NumberToString(i) + "&pf=cs");
    GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
    search_and_prefetch_urls.emplace_back(canonical_search_url, prefetch_url);
  }

  // 10 entries were added, but only 5 entries should be kept in the cache due
  // to the limit.
  for (auto& [search_url, prefetch_url] : search_and_prefetch_urls) {
    AddCacheEntry(search_url, prefetch_url);
  }
  EXPECT_EQ(5u, GetCacheEntriesSize());

  // Restore the cache from the prefs. Only 5 entries should be restored.
  ClearCache();
  ASSERT_EQ(0u, GetCacheEntriesSize());
  GetSearchPrefetchService().LoadFromPrefsForTesting();
  ASSERT_EQ(5u, GetCacheEntriesSize());

  // Restore the cache from the prefs after changing the max cache size from 5
  // to 3. Only 3 entries should be restored.
  ClearCache();
  ASSERT_EQ(0u, GetCacheEntriesSize());
  SetSearchPrefetchMaxCacheEntriesForTesting(3);
  GetSearchPrefetchService().LoadFromPrefsForTesting();
  ASSERT_EQ(3u, GetCacheEntriesSize());

  // Forcibly save the last 3 entries to the prefs.
  AddCacheEntry(search_and_prefetch_urls[0].first,
                search_and_prefetch_urls[0].second);

  // Restore the cache from the prefs after changing the max cache size from 3
  // to 5, but only 3 entries should be in the cache.
  ClearCache();
  ASSERT_EQ(0u, GetCacheEntriesSize());
  SetSearchPrefetchMaxCacheEntriesForTesting(5);
  GetSearchPrefetchService().LoadFromPrefsForTesting();
  ASSERT_EQ(3u, GetCacheEntriesSize());

  // New entries can be added up to 5.
  for (auto& [search_url, prefetch_url] : search_and_prefetch_urls) {
    AddCacheEntry(search_url, prefetch_url);
  }
  EXPECT_EQ(5u, GetCacheEntriesSize());

  // Reset the max cache size.
  SetSearchPrefetchMaxCacheEntriesForTesting(0);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       RegularSearchQueryWhenNoPrefetch) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL search_url = GetSearchServerQueryURL(search_terms);

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kNoPrefetch, 1);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       NonMatchingPrefetchURL) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  std::string search_terms_other = "other";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(
      GetWebContents(), GetSearchServerQueryURL(search_terms_other)));

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kNoPrefetch, 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.NavigationInterceptedToForwardingComplete", 0);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ErrorCausesNoFetch) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = kOmniboxErrorQuery;

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kRequestFailed);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kRequestFailed, prefetch_status.value());

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("other_query"), GetWebContents()));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kErrorBackoff, 1);

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));

  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 2u);

    // Check that we store two preloading attempts, where the first one fails
    // due to network request error and the second one fails due to error
    // backoff which is recorded as a failure.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            ToPreloadingFailureReason(
                SearchPrefetchServingReason::kRequestFailed),
            /*accurate=*/true,
            /*ready_time=*/
            kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       OmniboxEditTriggersPrefetch) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       OmniboxURLHasPfParam) {
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_GT(search_server_requests().size(), 0u);
  EXPECT_NE(std::string::npos,
            search_server_requests()[0].GetURL().spec().find("pf=cs"));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       OmniboxEditDoesNotTriggersPrefetch) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxSuggestNonPrefetchQuery;

  // Trigger an omnibox suggest fetch that does not have a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  WaitForDuration(base::Milliseconds(100));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       OmniboxNavigateToMatchingEntryStreaming) {
  set_service_deferral_type(SearchPreloadTestResponseDeferralType::kDeferBody);

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       HungRequestCanBeServed) {
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchServedBeforeHeaders) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.TakePrefetchResponseFromMemoryCache."
      "ResourceResponseReceived",
      false, 1);

  DispatchDelayedResponseTask();

  content::WaitForLoadStop(GetWebContents());

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
}

// After search prefetch is activated, it can fallback to a real navigation
// request after it receives an invalid prefetch response.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchFallbackFromError) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxErrorQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  // Wait until it is served to a real navigation.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  // Dispatch the response which is an invalid one.
  DispatchDelayedResponseTask();

  // Then dispatch the response to the fallback request.
  DispatchDelayedResponseTask();
  content::WaitForLoadStop(GetWebContents());

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("other_query"), GetWebContents()));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kErrorBackoff, 1);

  // It would receives two responses. The first one is for prefetch
  // navigation, which is not servable, and the other is for the fallback
  // navigation and it is servable.
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.ReceivedServableResponse2.Initial."
      "SuggestionPrefetch",
      /*can_be_served*/ false, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.ReceivedServableResponse2.Fallback."
      "SuggestionPrefetch",
      /*can_be_served*/ true, 1);
  content::RenderFrameHost* frame = GetWebContents()->GetPrimaryMainFrame();
  EXPECT_EQ(
      "",
      content::EvalJs(
          frame, "performance.getEntriesByType('navigation')[0].deliveryType"));
}

// Unclaimed prefetch fails on 3xx redirect without triggering error backoff.
//
// Scenario:
//
// 1. Start a suggestion prefetch for `kOmniboxRedirectQuery`
//    (`302_on_prefetch`).
// 2. Receive a 302 redirect before any navigation claims the prefetch, which
//    transitions its status to `SearchPrefetchStatus::kRequestFailed`.
// 3. Verify that error backoff is not triggered (a subsequent prefetch still
//    completes) and a regular navigation to the URL succeeds.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchRedirectBeforeServing) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  GURL prefetch_url = GetSearchServerQueryURL(kOmniboxRedirectQuery);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kRequestFailed);

  // A 3xx redirect should not trigger error backoff for subsequent prefetches.
  GURL next_prefetch_url = GetSearchServerQueryURL("other_query");
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(next_prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(next_prefetch_url),
                           SearchPrefetchStatus::kComplete);

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  EXPECT_TRUE(GetDocumentInnerHTML().contains("regular"));
}

// Claimed in-flight prefetch falls back to regular navigation on 3xx redirect.
//
// Scenario:
//
// 1. Trigger an omnibox suggestion prefetch for `kOmniboxRedirectQuery`
//    (`302_on_prefetch`) with response headers deferred.
// 2. Open the omnibox selection so the navigation claims the in-flight
//    prefetch loader before headers arrive.
// 3. Dispatch the 302 redirect to the prefetch request, triggering fallback to
//    a regular navigation request (without prefetch headers).
// 4. Dispatch the 200 OK response to the fallback request and verify that the
//    navigation commits the regular response without triggering error backoff.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchFallbackFromRedirect) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxRedirectQuery;

  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  // Wait until the in-flight prefetch loader is claimed by the navigation.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  // Dispatch the 302 redirect response to the prefetch request, triggering
  // fallback.
  DispatchDelayedResponseTask();

  // Dispatch the 200 OK response to the fallback navigation request.
  DispatchDelayedResponseTask();
  content::WaitForLoadStop(GetWebContents());

  auto inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));

  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.ReceivedServableResponse2.Initial."
      "SuggestionPrefetch",
      0);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.ReceivedServableResponse2.Fallback."
      "SuggestionPrefetch",
      /*sample=*/true, 1);

  // A 3xx redirect should not trigger error backoff.
  GURL next_prefetch_url = GetSearchServerQueryURL("other_query");
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(next_prefetch_url,
                                                        GetWebContents()));
  DispatchDelayedResponseTask();
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(next_prefetch_url),
                           SearchPrefetchStatus::kComplete);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchSecureSecurityState) {
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);
  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  // Wait until it is served to a real navigation.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  // Dispatch the response.
  DispatchDelayedResponseTask();
  content::WaitForLoadStop(GetWebContents());

  auto inner_html = GetDocumentInnerHTML();

  // Check we are on the prefetched page, and the security level is correct.
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  EXPECT_EQ(chrome_security_state::GetSecurityLevel(GetWebContents()),
            security_state::SECURE);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       PrefetchFallbackSecureSecurityState) {
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  std::string search_terms = kOmniboxErrorQuery;

  // Trigger an omnibox suggest fetch that has a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(search_terms), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();
  // Wait until it is served to the navigation.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  // Dispatch the response which is an invalid one. And then it would
  // fallback.
  DispatchDelayedResponseTask();

  // Dispatch the response for the fallback request.
  DispatchDelayedResponseTask();

  content::WaitForLoadStop(GetWebContents());

  auto inner_html = GetDocumentInnerHTML();

  // Check we fell back to the regular page, and the security level is
  // correct.
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
  EXPECT_EQ(chrome_security_state::GetSecurityLevel(GetWebContents()),
            security_state::SECURE);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ClearCacheRemovesPrefetch) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  ClearBrowsingCacheData(std::nullopt);
  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ClearCacheSearchRemovesPrefetch) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  ClearBrowsingCacheData(GURL(GetSearchServerQueryURLWithNoQuery("/")));
  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ClearCacheOtherSavesCache) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  ClearBrowsingCacheData(GetSuggestServerURL("/"));
  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       ChangeDSESameOriginClearsPrefetches) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  SetDSEWithURL(GetSearchServerQueryURL("blah/q={searchTerms}&extra_stuff"),
                false);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_P(SearchPrefetchServiceEnabledWithNVSBrowserTest,
                       ChangeDSECrossOriginClearsPrefetches) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  SetDSEWithURL(GetSuggestServerURL("/q={searchTerms}"), false);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ChangeDSESameDoesntClearPrefetches) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  UpdateButChangeNothingInDSE();

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       NoPrefetchWhenJSDisabled) {
  base::HistogramTester histogram_tester;
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kWebKitJavascriptEnabled, false);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kJavascriptDisabled, 1);

  // Navigate to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), prefetch_url));
  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // Check that we set the correct EligibilityReason in case prefetch is
    // ineligibile due to WebKitJavascriptEnabled.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kJavascriptDisabled,
            content::PreloadingHoldbackStatus::kUnspecified,
            content::PreloadingTriggeringOutcome::kUnspecified,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true),
    };
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       NoPrefetchWhenJSDisabledOnDSE) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(prefetch_url, GURL(),
                                      ContentSettingsType::JAVASCRIPT,
                                      CONTENT_SETTING_BLOCK);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kJavascriptDisabled, 1);

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       NoServeWhenJSDisabled) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kWebKitJavascriptEnabled, false);

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kJavascriptDisabled, 1);
  // The prefetch request and the new non-prefetched served request.
  EXPECT_EQ(2u, search_server_request_count());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       NoServeWhenJSDisabledOnDSE) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(prefetch_url, GURL(),
                                      ContentSettingsType::JAVASCRIPT,
                                      CONTENT_SETTING_BLOCK);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kJavascriptDisabled, 1);
  // The prefetch request and the new non-prefetched served request.
  EXPECT_EQ(2u, search_server_request_count());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       NoServeLinkClick) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());
  EXPECT_EQ(1u, search_server_request_count());

  // Link click.
  content::TestNavigationManager navigation_manager(GetWebContents(),
                                                    search_url);
  GetWebContents()->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          search_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK),
      /*navigation_handle_callback=*/{});
  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());

  EXPECT_EQ(2u, search_server_request_count());
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kPostReloadFormOrLink, 1);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest, NoServeReload) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());
  EXPECT_EQ(2u, search_server_request_count());

  // Reload.
  content::TestNavigationObserver load_observer(GetWebContents());
  GetWebContents()->GetController().Reload(content::ReloadType::NORMAL, false);
  load_observer.Wait();

  EXPECT_EQ(3u, search_server_request_count());
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kPostReloadFormOrLink, 1);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest, NoServePost) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());
  EXPECT_EQ(1u, search_server_request_count());

  // Post request.
  content::TestNavigationManager navigation_manager(GetWebContents(),
                                                    search_url);
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          search_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_TYPED);
  std::string post_data = "test=body";
  params.post_data = network::ResourceRequestBody::CreateFromCopyOfBytes(
      base::as_byte_span(post_data));
  GetWebContents()->OpenURL(params, /*navigation_handle_callback=*/{});
  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());

  EXPECT_EQ(2u, search_server_request_count());
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kPostReloadFormOrLink, 1);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       OnlyStreamedResponseCanServePartialRequest) {
  set_service_deferral_type(SearchPreloadTestResponseDeferralType::kDeferBody);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());

  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       DontInterceptSubframes) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  GURL navigation_url = GetSearchServerQueryURLWithSubframeLoad(search_terms);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), navigation_url));

  const auto& requests = search_server_requests();
  EXPECT_EQ(3u, requests.size());
  // This flow should have resulted in a prefetch of the search terms, a main
  // frame navigation to the special subframe loader page, and a navigation to
  // the subframe that matches the prefetch URL.

  // 2 requests should be to the search terms directly, one for the prefetch
  // and one for the subframe (that can't be served from the prefetch cache).
  EXPECT_EQ(
      2, std::ranges::count_if(requests, [search_terms](const auto& request) {
        return request.relative_url.find(kLoadInSubframe) ==
                   std::string::npos &&
               request.relative_url.find(search_terms) != std::string::npos;
      }));
  // 1 request should specify to load content in a subframe but also contain
  // the search terms.
  EXPECT_EQ(
      1, std::ranges::count_if(requests, [search_terms](const auto& request) {
        return request.relative_url.find(kLoadInSubframe) !=
                   std::string::npos &&
               request.relative_url.find(search_terms) != std::string::npos;
      }));
}

void RunFirstParam(base::RepeatingClosure closure,
                   blink::ServiceWorkerStatusCode status) {
  ASSERT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
  closure.Run();
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ServiceWorkerServedPrefetchVisibleToWebRequest) {
  const GURL worker_url = GetSearchServerQueryURLWithNoQuery(kServiceWorkerUrl);
  const std::string kEnableNavigationPreloadScript = R"(
      self.addEventListener('activate', event => {
          event.waitUntil(self.registration.navigationPreload.enable());
        });
      self.addEventListener('fetch', event => {
          if (event.preloadResponse !== undefined) {
            event.respondWith(
              (async function() {
                const response = await event.preloadResponse;
                if (response) return response;
                return fetch(event.request);
              })()
            );
          }
        });
      )";
  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  RegisterStaticFile(kServiceWorkerUrl, kEnableNavigationPreloadScript,
                     "text/javascript");

  extensions::TestExtensionDir test_extension_dir;
  test_extension_dir.WriteManifest(
      R"({
           "name": "WebRequest Monitor",
           "manifest_version": 3,
           "version": "0.1",
           "permissions": ["webRequest"],
           "host_permissions": ["*://*/*"],
           "background": { "service_worker": "background.js" }
         })");
  test_extension_dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                               R"(
        var observed_main_frame = false;
        chrome.webRequest.onBeforeRequest.addListener(function(details) {
          if (details.type === 'main_frame' && details.tabId >= 0 &&
              details.url.indexOf('prefetch_content') !== -1) {
            observed_main_frame = true;
          }
        }, {urls: ["*://*/*"]});
        chrome.test.sendMessage('ready');
      )");

  ExtensionTestMessageListener ready_listener("ready");
  extensions::ChromeTestExtensionLoader extension_loader(
      browser()->GetProfile());
  scoped_refptr<const extensions::Extension> extension =
      extension_loader.LoadExtension(test_extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  auto* service_worker_context = browser()
                                     ->GetProfile()
                                     ->GetDefaultStoragePartition()
                                     ->GetServiceWorkerContext();

  base::RunLoop run_loop;
  blink::mojom::ServiceWorkerRegistrationOptions options(
      GetSearchServerQueryURLWithNoQuery("/"),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  service_worker_context->RegisterServiceWorker(
      worker_url, key, options, content::GlobalRenderFrameHostId(),
      base::BindOnce(&RunFirstParam, run_loop.QuitClosure()));
  run_loop.Run();

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  ExtensionTestMessageListener check_listener;
  extensions::BackgroundScriptExecutor::ExecuteScriptAsync(
      browser()->GetProfile(), extension->id(),
      "chrome.test.sendMessage(observed_main_frame ? 'seen' : 'not_seen');");
  EXPECT_TRUE(check_listener.WaitUntilSatisfied());
  EXPECT_EQ("seen", check_listener.message());
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       ServiceWorkerServedPrefetchWithPreload) {
  const GURL worker_url = GetSearchServerQueryURLWithNoQuery(kServiceWorkerUrl);
  const std::string kEnableNavigationPreloadScript = R"(
      self.addEventListener('activate', event => {
          event.waitUntil(self.registration.navigationPreload.enable());
        });
      self.addEventListener('fetch', event => {
          if (event.preloadResponse !== undefined) {
            event.respondWith(
              (async function() {
                const response = await event.preloadResponse;
                if (response) return response;
                return fetch(event.request);
              })()
            );
          }
        });
      )";
  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  RegisterStaticFile(kServiceWorkerUrl, kEnableNavigationPreloadScript,
                     "text/javascript");

  auto* service_worker_context = browser()
                                     ->GetProfile()
                                     ->GetDefaultStoragePartition()
                                     ->GetServiceWorkerContext();

  base::RunLoop run_loop;
  blink::mojom::ServiceWorkerRegistrationOptions options(
      GetSearchServerQueryURLWithNoQuery("/"),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  service_worker_context->RegisterServiceWorker(
      worker_url, key, options, content::GlobalRenderFrameHostId(),
      base::BindOnce(&RunFirstParam, run_loop.QuitClosure()));
  run_loop.Run();

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  auto inner_html = GetDocumentInnerHTML();

  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       RequestTimingIsNonNegative) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  content::RenderFrameHost* frame = GetWebContents()->GetPrimaryMainFrame();

  // Check the request total time is non-negative.
  std::string script =
      "window.performance.timing."
      "responseEnd - window.performance.timing.requestStart";
  EXPECT_LE(0, content::EvalJs(frame, script));

  // Check the response time is non-negative.
  script =
      "window.performance.timing."
      "responseEnd - window.performance.timing.responseStart";
  EXPECT_LE(0, content::EvalJs(frame, script));

  // Check request start is after (or the same as) navigation start.
  script =
      "window.performance.timing."
      "requestStart - window.performance.timing.navigationStart";
  EXPECT_LE(0, content::EvalJs(frame, script));

  // Check response end is after (or the same as) navigation start.
  script =
      "window.performance.timing."
      "responseEnd - window.performance.timing.navigationStart";
  EXPECT_LE(0, content::EvalJs(frame, script));
}

// WebContentsDelegate to set UserAgentOverrideOption for SearchPrefetch.
class ScopedUserAgentOverrideTestDelegate
    : public content::WebContentsDelegate {
 public:
  explicit ScopedUserAgentOverrideTestDelegate(
      content::WebContents& web_contents)
      : web_contents_(web_contents.GetWeakPtr()) {
    web_contents_->SetDelegate(this);
  }
  ~ScopedUserAgentOverrideTestDelegate() override {
    if (web_contents_) {
      web_contents_->SetDelegate(nullptr);
    }
  }

  content::NavigationController::UserAgentOverrideOption
  ShouldOverrideUserAgentForPreloading(const GURL& url) override {
    return override_option_;
  }

  void ForceEnableOverride() {
    override_option_ = content::NavigationController::UA_OVERRIDE_TRUE;
  }
  void ForceDisableOverride() {
    override_option_ = content::NavigationController::UA_OVERRIDE_FALSE;
  }

 private:
  content::NavigationController::UserAgentOverrideOption override_option_ =
      content::NavigationController::UA_OVERRIDE_INHERIT;
  base::WeakPtr<content::WebContents> web_contents_;
};

// Tests that User-Agent header override is correctly reflected based on the
// value of UserAgentOverrideOption.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       RespectUserAgentOverride) {
  const std::string search_terms_1 = "prefetch_content_1";
  const std::string search_terms_2 = "prefetch_content_2";

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  // Set User-Agent override.
  const std::string fake_user_agent = "fake";
  GetWebContents()->SetUserAgentOverride(
      blink::UserAgentOverride::UserAgentOnly(fake_user_agent),
      /*override_in_new_tabs=*/false);
  ScopedUserAgentOverrideTestDelegate ua_override_delegate(*GetWebContents());

  // Enable UA override and start prefetching.
  {
    ua_override_delegate.ForceEnableOverride();
    auto [prefetch_url, search_url] =
        GetSearchPrefetchAndNonPrefetch(search_terms_1);
    GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
    EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                          GetWebContents()));
    WaitUntilStatusChangesTo(canonical_search_url,
                             SearchPrefetchStatus::kComplete);
    auto prefetch_status =
        search_prefetch_service->GetSearchPrefetchStatusForTesting(
            canonical_search_url);
    ASSERT_TRUE(prefetch_status.has_value());
    EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

    const auto& requests = this->search_server_requests();
    EXPECT_EQ(requests.size(), 1u);

    // Overriding User-Agent is used.
    const auto& headers = requests[0].headers;
    EXPECT_TRUE(headers.contains("User-Agent"));
    ASSERT_EQ(headers.at("User-Agent"), fake_user_agent);
  }
  // Disable UA override and start prefetching.
  {
    ua_override_delegate.ForceDisableOverride();
    auto [prefetch_url, search_url] =
        GetSearchPrefetchAndNonPrefetch(search_terms_2);
    GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
    EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                          GetWebContents()));
    WaitUntilStatusChangesTo(canonical_search_url,
                             SearchPrefetchStatus::kComplete);
    auto prefetch_status =
        search_prefetch_service->GetSearchPrefetchStatusForTesting(
            canonical_search_url);
    ASSERT_TRUE(prefetch_status.has_value());
    EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

    const auto& requests = this->search_server_requests();
    EXPECT_EQ(requests.size(), 2u);

    // Overriding User-Agent is ignored correctly.
    const auto& headers = requests[1].headers;
    EXPECT_TRUE(headers.contains("User-Agent"));
    ASSERT_NE(headers.at("User-Agent"), fake_user_agent);
  }
}

class SearchPrefetchServiceBFCacheTest : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchServiceBFCacheTest() {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetBasicBackForwardCacheFeatureForTesting(
            {{kSearchPrefetchServicePrefetching, {{"cache_size", "1"}}},
             {features::kBackForwardCache,
              {{"ignore_outstanding_network_request_for_testing", "true"}}}}),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceBFCacheTest,
                       BackForwardPrefetchServedFromBFCache) {
  // This test prefetches and serves two SRP responses. It then navigates back
  // then forward, the back navigation should not be cached, due to cache limit
  // size of 1, the second navigation should be cached.

  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // The prefetch should be served, and only 1 request should be issued.
  EXPECT_EQ(1u, search_server_requests().size());
  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  search_terms = "prefetch_content_2";
  prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(),
                                     GetSearchServerQueryURL(search_terms)));

  // The page should be restored from BF cache.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectTotalCount("BackForwardCache.HistoryNavigationOutcome",
                                    0);

  content::TestNavigationObserver back_load_observer(GetWebContents());
  GetWebContents()->GetController().GoBack();
  back_load_observer.Wait();

  // The page should be restored from BF cache.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectUniqueSample(
      "BackForwardCache.HistoryNavigationOutcome", 0 /* Restored */, 1);

  content::TestNavigationObserver forward_load_observer(GetWebContents());
  GetWebContents()->GetController().GoForward();
  forward_load_observer.Wait();

  // The page should be restored from BF cache.
  EXPECT_EQ(2u, search_server_requests().size());
  inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
  histogram_tester.ExpectUniqueSample(
      "BackForwardCache.HistoryNavigationOutcome", 0 /* Restored */, 2);
}

class SearchPrefetchServiceZeroCacheTimeBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchServiceZeroCacheTimeBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kSearchPrefetchServicePrefetching,
          {{"prefetch_caching_limit_ms", "10"},
           {"max_attempts_per_caching_duration", "3"},
           {"device_memory_threshold_MB", "0"}}}},
        {});

    // Hang responses so the status will stay as InFlight until the entry is
    // removed.
    set_service_deferral_type(
        SearchPreloadTestResponseDeferralType::kDeferHeader);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceZeroCacheTimeBrowserTest,
                       ExpireAfterDuration) {
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  // Make sure a new fetch doesn't happen before expiry.
  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());

  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);
  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kCanBeServed, 1);

  // Prefetch should be gone now.
  EXPECT_FALSE(prefetch_status.has_value());
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceZeroCacheTimeBrowserTest,
                       PrefetchRateLimitingClearsAfterRemoval) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("prefetch_1"), GetWebContents()));
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("prefetch_2"), GetWebContents()));
  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("prefetch_3"), GetWebContents()));
  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("prefetch_4"), GetWebContents()));

  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(GetSearchServerQueryURL("prefetch_1")),
      std::nullopt);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("prefetch_4"), GetWebContents()));
}

class SearchPrefetchServiceZeroErrorTimeBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchServiceZeroErrorTimeBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kSearchPrefetchServicePrefetching,
          {{"error_backoff_duration_ms", "10"},
           {"device_memory_threshold_MB", "0"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceZeroErrorTimeBrowserTest,
                       ErrorClearedAfterDuration) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = kOmniboxErrorQuery;

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kRequestFailed);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kRequestFailed, prefetch_status.value());

  WaitForDuration(base::Milliseconds(30));

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(
      GetSearchServerQueryURL("other_query"), GetWebContents()));
}

class SearchPrefetchServiceLowMemoryDeviceBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchServiceLowMemoryDeviceBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kSearchPrefetchServicePrefetching,
          {{"device_memory_threshold_MB", "2000000000"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceLowMemoryDeviceBrowserTest,
                       NoFetchWhenLowMemoryDevice) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_FALSE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                         GetWebContents()));
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);

  EXPECT_FALSE(prefetch_status.has_value());
}

class GooglePFTest : public InProcessBrowserTest {
 public:
  GooglePFTest() = default;

  void SetUpOnMainThread() override {
    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(model);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);
    ASSERT_TRUE(model->loaded());
  }
};

IN_PROC_BROWSER_TEST_F(GooglePFTest, BaseGoogleSearchHasPFForPrefetch) {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  auto* default_search = template_url_service->GetDefaultSearchProvider();

  TemplateURLRef::SearchTermsArgs search_terms_args =
      TemplateURLRef::SearchTermsArgs(std::u16string());
  search_terms_args.prefetch_param = "cs";

  std::string generated_url = default_search->url_ref().ReplaceSearchTerms(
      search_terms_args, template_url_service->search_terms_data(), nullptr);
  EXPECT_TRUE(generated_url.contains("pf=cs"));
}

IN_PROC_BROWSER_TEST_F(GooglePFTest, BaseGoogleSearchNoPFForNonPrefetch) {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  auto* default_search = template_url_service->GetDefaultSearchProvider();

  TemplateURLRef::SearchTermsArgs search_terms_args =
      TemplateURLRef::SearchTermsArgs(std::u16string());
  search_terms_args.prefetch_param = "";

  std::string generated_url = default_search->url_ref().ReplaceSearchTerms(
      search_terms_args, template_url_service->search_terms_data(), nullptr);
  EXPECT_FALSE(generated_url.contains("pf="));
}

class GooglePFTestFieldTrialOverride : public GooglePFTest {
 public:
  GooglePFTestFieldTrialOverride() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kSearchNavigationPrefetch, {{"suggest_prefetch_param", "spp"},
                                    {"navigation_prefetch_param", "npp"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GooglePFTestFieldTrialOverride,
                       BaseGoogleSearchHasPFForPrefetch) {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  auto* default_search = template_url_service->GetDefaultSearchProvider();

  TemplateURLRef::SearchTermsArgs search_terms_args =
      TemplateURLRef::SearchTermsArgs(std::u16string());

  // Check kSuggestPrefetchParam.
  search_terms_args.prefetch_param = kSuggestPrefetchParam.Get();

  std::string suggest_generated_url =
      default_search->url_ref().ReplaceSearchTerms(
          search_terms_args, template_url_service->search_terms_data(),
          nullptr);
  EXPECT_TRUE(suggest_generated_url.contains("pf=spp"));

  // Check kNavigationPrefetchParam.
  search_terms_args.prefetch_param = kNavigationPrefetchParam.Get();

  std::string navigation_generated_url =
      default_search->url_ref().ReplaceSearchTerms(
          search_terms_args, template_url_service->search_terms_data(),
          nullptr);
  EXPECT_TRUE(navigation_generated_url.contains("pf=npp"));
}

class GooglePFTestDefaultFieldTrialValue : public GooglePFTest {
 public:
  GooglePFTestDefaultFieldTrialValue() {
    feature_list_.InitAndEnableFeature(kSearchNavigationPrefetch);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GooglePFTestDefaultFieldTrialValue,
                       BaseGoogleSearchHasPFForPrefetch) {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  auto* default_search = template_url_service->GetDefaultSearchProvider();

  TemplateURLRef::SearchTermsArgs search_terms_args =
      TemplateURLRef::SearchTermsArgs(std::u16string());

  // Check kSuggestPrefetchParam.
  search_terms_args.prefetch_param = kSuggestPrefetchParam.Get();

  std::string suggest_generated_url =
      default_search->url_ref().ReplaceSearchTerms(
          search_terms_args, template_url_service->search_terms_data(),
          nullptr);
  EXPECT_TRUE(suggest_generated_url.contains("pf=cs"));

  // Check kNavigationPrefetchParam.
  search_terms_args.prefetch_param = kNavigationPrefetchParam.Get();

  std::string navigation_generated_url =
      default_search->url_ref().ReplaceSearchTerms(
          search_terms_args, template_url_service->search_terms_data(),
          nullptr);
  EXPECT_TRUE(navigation_generated_url.contains("pf=op"));
}

class SearchPrefetchServiceNavigationPrefetchBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchPrefetchServiceNavigationPrefetchBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"}}},
        {kSearchNavigationPrefetch, {}}};

    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  void SetUpOnMainThread() override {
    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();
    // Initialize PreloadingAttempt for this test suite.
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
  attempt_entry_builder(content::PreloadingPredictor predictor) {
    return std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
        predictor);
  }

  std::unique_ptr<content::test::PreloadingPredictionUkmEntryBuilder>
  prediction_entry_builder(content::PreloadingPredictor predictor) {
    return std::make_unique<content::test::PreloadingPredictionUkmEntryBuilder>(
        predictor);
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

 private:
  base::ScopedMockElapsedTimersForTest scoped_test_timer_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchIsServedMouseDown) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = "terms of service";

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile())
      ->OnNavigationLikely(1, autocomplete_match,
                           NavigationPredictor::kMouseDown,
                           /*initiator_web_contents=*/nullptr,
                           /*target_web_contents=*/GetWebContents());

  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(autocomplete_match.destination_url),
      SearchPrefetchStatus::kComplete);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(autocomplete_match.destination_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  // Navigate.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());

  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    auto prediction_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Prediction::kEntryName,
        content::test::GetPreloadingPredictionUkmMetrics());

    // Check that we store one PreloadingPrediction and PreloadingAttempt for
    // kOmniboxMousePredictor.
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);
    EXPECT_EQ(prediction_ukm_entries.size(), 1u);

    // Check that PreloadingAttempt is successful and accurately triggered.
    std::vector<UkmEntry> expected_prediction_entries = {
        prediction_entry_builder(
            chrome_preloading_predictor::kOmniboxMousePredictor)
            ->BuildEntry(ukm_source_id,
                         /*confidence=*/100,
                         /*accurate_prediction=*/true)};
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder(
            chrome_preloading_predictor::kOmniboxMousePredictor)
            ->BuildEntry(ukm_source_id, content::PreloadingType::kPrefetch,
                         content::PreloadingEligibility::kEligible,
                         content::PreloadingHoldbackStatus::kAllowed,
                         content::PreloadingTriggeringOutcome::kSuccess,
                         content::PreloadingFailureReason::kUnspecified,
                         /*accurate=*/true,
                         /*ready_time=*/kMockElapsedTime)};
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
    EXPECT_THAT(prediction_ukm_entries,
                testing::UnorderedElementsAreArray(expected_prediction_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               prediction_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchIsServedArrowDown) {
  SetDSEWithURL(
      GetSearchServerQueryURL("{searchTerms}&{google:google:assistedQueryStats}"
                              "{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = "terms of service";

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile())
      ->OnNavigationLikely(1, autocomplete_match,
                           NavigationPredictor::kUpOrDownArrowButton,
                           /*initiator_web_contents=*/nullptr,
                           /*target_web_contents=*/GetWebContents());

  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(autocomplete_match.destination_url),
      SearchPrefetchStatus::kComplete);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(autocomplete_match.destination_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  // Navigate.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());

  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    auto prediction_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Prediction::kEntryName,
        content::test::GetPreloadingPredictionUkmMetrics());

    // Check that we store one PreloadingPrediction and PreloadingAttempt for
    // kOmniboxSearchPredictor.
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);
    EXPECT_EQ(prediction_ukm_entries.size(), 1u);

    // Check that PreloadingAttempt is successful and accurately triggered.
    std::vector<UkmEntry> expected_prediction_entries = {
        prediction_entry_builder(
            chrome_preloading_predictor::kOmniboxSearchPredictor)
            ->BuildEntry(ukm_source_id,
                         /*confidence=*/100,
                         /*accurate_prediction=*/true)};
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder(
            chrome_preloading_predictor::kOmniboxSearchPredictor)
            ->BuildEntry(ukm_source_id, content::PreloadingType::kPrefetch,
                         content::PreloadingEligibility::kEligible,
                         content::PreloadingHoldbackStatus::kAllowed,
                         content::PreloadingTriggeringOutcome::kSuccess,
                         content::PreloadingFailureReason::kUnspecified,
                         /*accurate=*/true,
                         /*ready_time=*/kMockElapsedTime)};
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
    EXPECT_THAT(prediction_ukm_entries,
                testing::UnorderedElementsAreArray(expected_prediction_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               prediction_ukm_entries, expected_attempt_entries);
  }
}

// Enter key-down uses the touch down prefetch path, including the shared
// `kOmniboxTouchDownPredictor`.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchStartedEnterKeyDown) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());

  AutocompleteMatch autocomplete_match = CreateSearchSuggestionMatch(
      "terms of service", "terms of service", false);
  EXPECT_TRUE(search_prefetch_service->OnNavigationLikely(
      0, autocomplete_match, NavigationPredictor::kEnterKeyDown,
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetWebContents()));
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(autocomplete_match.destination_url),
      SearchPrefetchStatus::kComplete);

  // Navigate to flush the PreloadingPrediction UKM.
  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch("terms of service");
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  auto prediction_ukm_entries = test_ukm_recorder()->GetEntries(
      Preloading_Prediction::kEntryName,
      content::test::GetPreloadingPredictionUkmMetrics());
  ASSERT_EQ(prediction_ukm_entries.size(), 1u);
  EXPECT_EQ(
      prediction_ukm_entries[0].metrics.at(
          Preloading_Prediction::kPreloadingPredictorName),
      chrome_preloading_predictor::kOmniboxTouchDownPredictor.ukm_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchIsServedTouchDown) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = "terms of service";

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile())
      ->OnNavigationLikely(1, autocomplete_match,
                           NavigationPredictor::kTouchDown,
                           /*initiator_web_contents=*/nullptr,
                           /*target_web_contents=*/GetWebContents());

  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(autocomplete_match.destination_url),
      SearchPrefetchStatus::kComplete);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(autocomplete_match.destination_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  // Navigate.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());

  auto inner_html = GetDocumentInnerHTML();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));

  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    auto prediction_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Prediction::kEntryName,
        content::test::GetPreloadingPredictionUkmMetrics());

    // Check that we store one PreloadingPrediction and PreloadingAttempt for
    // kOmniboxTouchDownPredictor.
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);
    EXPECT_EQ(prediction_ukm_entries.size(), 1u);

    // Check that PreloadingAttempt is successful and accurately triggered.
    std::vector<UkmEntry> expected_prediction_entries = {
        prediction_entry_builder(
            chrome_preloading_predictor::kOmniboxTouchDownPredictor)
            ->BuildEntry(ukm_source_id,
                         /*confidence=*/100,
                         /*accurate_prediction=*/true)};
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder(
            chrome_preloading_predictor::kOmniboxTouchDownPredictor)
            ->BuildEntry(ukm_source_id, content::PreloadingType::kPrefetch,
                         content::PreloadingEligibility::kEligible,
                         content::PreloadingHoldbackStatus::kAllowed,
                         content::PreloadingTriggeringOutcome::kSuccess,
                         content::PreloadingFailureReason::kUnspecified,
                         /*accurate=*/true,
                         /*ready_time=*/kMockElapsedTime)};
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
    EXPECT_THAT(prediction_ukm_entries,
                testing::UnorderedElementsAreArray(expected_prediction_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               prediction_ukm_entries, expected_attempt_entries);
  }
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchDoesNotReplaceError) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxErrorQuery;
  std::string user_input = "terms";
  AddNewSuggestionRule(user_input, {user_input, search_terms},
                       /*prefetch_index=*/-1, /*prerender_index=*/-1);

  // Trigger an omnibox suggest fetch that does not have a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(user_input), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kRequestFailed);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kRequestFailed, prefetch_status.value());

  location_bar->GetOmniboxController()->edit_model()->SetPopupSelection(
      OmniboxPopupSelection(1));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kRequestFailed, prefetch_status.value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchIsServedForOmniboxOpenSelection) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = "terms of service";
  std::string user_input = "terms";
  AddNewSuggestionRule(user_input, {user_input, search_terms},
                       /*prefetch_index=*/-1, /*prerender_index=*/-1);

  // Trigger an omnibox suggest fetch that does not have a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(user_input), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));

  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  location_bar->GetOmniboxController()->edit_model()->SetPopupSelection(
      OmniboxPopupSelection(1));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  // Wait until it is served to the navigation.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       DSEDoesNotAllowPrefetch) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      false);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = "terms of service";
  std::string user_input = "terms";
  AddNewSuggestionRule(user_input, {user_input, search_terms},
                       /*prefetch_index=*/-1, /*prerender_index=*/-1);

  // Trigger an omnibox suggest fetch that does not have a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(user_input), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());
  GURL canonical_search_url = GetCanonicalSearchURL(
      autocomplete_controller->result().match_at(0).destination_url);

  location_bar->GetOmniboxController()->edit_model()->SetPopupSelection(
      OmniboxPopupSelection(1));

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());

  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();

  // Suggestion server does not suggest the user agent to prefetch the resource,
  // so there should be no prefetch attempt.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  content::WaitForLoadStop(GetWebContents());

  auto inner_html = GetDocumentInnerHTML();
  EXPECT_TRUE(inner_html.contains("regular"));
  EXPECT_FALSE(inner_html.contains("prefetch"));
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       PrefetchIsNotCancelled) {
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = kOmniboxSuggestPrefetchQuery;

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, true);
  AutocompleteResult autocomplete_result;
  autocomplete_result.AppendMatches({autocomplete_match});
  SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile())
      ->OnResultChanged(/*initiator_web_contents=*/nullptr,
                        /*target_web_contents=*/GetWebContents(),
                        autocomplete_result);

  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(autocomplete_match.destination_url),
      SearchPrefetchStatus::kCanBeServed);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(autocomplete_match.destination_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  // Change the autocomplete to remove "porgs" entirely.
  autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, true);
  autocomplete_result.Reset();
  autocomplete_result.AppendMatches({autocomplete_match});
  SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile())
      ->OnResultChanged(/*initiator_web_contents=*/nullptr,
                        /*target_web_contents=*/GetWebContents(),
                        autocomplete_result);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      GetCanonicalSearchURL(autocomplete_match.destination_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());
}

// Fallback navigation follows subsequent 3xx redirects to final destination.
//
// Scenario:
//
// 1. Start a navigation prefetch for `kOmniboxAlwaysRedirectQuery`
//    (`302_always`) with response headers deferred, and start a real
//    navigation that claims the in-flight prefetch loader.
// 2. Dispatch a 302 redirect to the in-flight prefetch, triggering
//    `Fallback()`.
// 3. Dispatch a 302 redirect to the fallback navigation request, which is
//    forwarded to `NavigationURLLoaderImpl` to follow the redirect.
// 4. Dispatch 200 OK for `/redirected.html` and verify that the navigation
//    commits the redirected page instead of failing with `net::ERR_ABORTED`.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchFallbackFromRedirectFollowsRedirect) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  RegisterStaticFile("/redirected.html",
                     "<html><body> redirected </body></html>", "text/html");
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);
  base::HistogramTester histogram_tester;

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = kOmniboxAlwaysRedirectQuery;
  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  EXPECT_TRUE(search_prefetch_service->OnNavigationLikely(
      1, autocomplete_match, NavigationPredictor::kTouchDown,
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetWebContents()));

  GURL canonical_search_url =
      GetCanonicalSearchURL(autocomplete_match.destination_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);

  auto [_, search_url] = GetSearchPrefetchAndNonPrefetch(search_terms);
  content::TestNavigationObserver nav_observer(GetWebContents());
  GetWebContents()->GetController().LoadURL(search_url, content::Referrer(),
                                            ui::PAGE_TRANSITION_GENERATED,
                                            std::string());

  // Wait until the in-flight navigation prefetch is claimed by the navigation.
  WaitUntilStatusChangesTo(canonical_search_url, std::nullopt);

  // 1. Dispatch 302 redirect for the in-flight prefetch -> triggers Fallback().
  DispatchDelayedResponseTask();
  // 2. Dispatch 302 redirect for the fallback navigation request -> forwarded
  //    to NavigationURLLoaderImpl, which follows the redirect.
  DispatchDelayedResponseTask();
  // 3. Dispatch 200 OK for /redirected.html.
  DispatchDelayedResponseTask();

  nav_observer.Wait();
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(GetSearchServerQueryURLWithNoQuery("/redirected.html"),
            GetWebContents()->GetLastCommittedURL());
  EXPECT_TRUE(GetDocumentInnerHTML().contains("redirected"));

  // Because the fallback request also redirects, `NavigationURLLoaderImpl`
  // resets this single-request loader on redirect before `OnComplete()`,
  // recording `kStartedServing`.
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kStartedServing, 1);
}

// Redirect arriving between prefetch claim and activation defers fallback.
//
// Scenario:
//
// 1. Intercept only the prefetch request (`Sec-Purpose: prefetch`) via
//    `content::URLLoaderInterceptor` to hold it in-flight, while letting the
//    subsequent fallback request pass through to `EmbeddedTestServer`.
// 2. Call `TakePrefetchResponseFromMemoryCache()` directly and hold
//    `serving_handler` (`SetUpForwardingClient()`) uninvoked, freezing the
//    loader in the `!streaming_prefetch_request_ && !is_activated_` window.
// 3. Deliver a 302 redirect via `prefetch_loader_client` and verify that
//    `StartOrScheduleFallback()` immediately disconnects the prefetch pipe and
//    schedules fallback.
// 4. Invoke `serving_handler` and verify that the scheduled `Fallback()` runs
//    against `EmbeddedTestServer` and serves the regular 200 OK response.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceNavigationPrefetchBrowserTest,
                       NavigationPrefetchRedirectBeforeActivation) {
  class StubNetworkURLLoader : public network::mojom::URLLoader {
   public:
    void FollowRedirect(
        network::HttpRequestHeadersUpdateParams headers_update_params,
        const std::optional<GURL>& new_url) override {}
    void SetPriority(net::RequestPriority priority,
                     int32_t intra_priority_value) override {}
  };

  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  base::HistogramTester histogram_tester;

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "deferred_redirect_query";
  auto [_, search_url] = GetSearchPrefetchAndNonPrefetch(search_terms);

  StubNetworkURLLoader stub_loader;
  mojo::Receiver<network::mojom::URLLoader> prefetch_loader_receiver(
      &stub_loader);
  mojo::Remote<network::mojom::URLLoaderClient> prefetch_loader_client;
  base::test::TestFuture<void> prefetch_intercepted_future;
  base::test::TestFuture<void> prefetch_disconnected_future;

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) -> bool {
        if (!params->url_request.headers.HasHeader(
                blink::kSecPurposeHeaderName)) {
          return false;
        }
        content::GetUIThreadTaskRunner({})->PostTask(
            FROM_HERE,
            base::BindOnce(
                [](mojo::Receiver<network::mojom::URLLoader>* receiver,
                   mojo::Remote<network::mojom::URLLoaderClient>* client,
                   base::OnceClosure on_disconnect,
                   base::OnceClosure on_intercepted,
                   mojo::PendingReceiver<network::mojom::URLLoader>
                       pending_receiver,
                   mojo::PendingRemote<network::mojom::URLLoaderClient>
                       pending_client) {
                  receiver->Bind(std::move(pending_receiver));
                  receiver->set_disconnect_handler(std::move(on_disconnect));
                  client->Bind(std::move(pending_client));
                  std::move(on_intercepted).Run();
                },
                &prefetch_loader_receiver, &prefetch_loader_client,
                prefetch_disconnected_future.GetCallback(),
                prefetch_intercepted_future.GetCallback(),
                std::move(params->receiver), params->client.Unbind()));
        return true;
      }));

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  EXPECT_TRUE(search_prefetch_service->OnNavigationLikely(
      1, autocomplete_match, NavigationPredictor::kTouchDown,
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetWebContents()));

  GURL canonical_search_url =
      GetCanonicalSearchURL(autocomplete_match.destination_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kCanBeServed);
  ASSERT_TRUE(prefetch_intercepted_future.Wait());

  // Claim the in-flight prefetch loader (`ClearOwnerPointer()`), leaving
  // `SetUpForwardingClient()` (`serving_handler`) not yet invoked.
  network::ResourceRequest serving_request;
  serving_request.url = search_url;
  serving_request.method = net::HttpRequestHeaders::kGetMethod;
  serving_request.is_outermost_main_frame = true;
  serving_request.transition_type =
      ui::PAGE_TRANSITION_GENERATED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR;
  SearchPrefetchURLLoader::RequestHandler serving_handler =
      search_prefetch_service->TakePrefetchResponseFromMemoryCache(
          serving_request);
  ASSERT_TRUE(serving_handler);
  EXPECT_FALSE(search_prefetch_service
                   ->GetSearchPrefetchStatusForTesting(canonical_search_url)
                   .has_value());

  // Deliver a 302 redirect to the claimed-but-unactivated prefetch loader and
  // wait until `StartOrScheduleFallback()` resets the prefetch URLLoader pipe.
  net::RedirectInfo redirect_info;
  redirect_info.status_code = net::HTTP_FOUND;
  redirect_info.new_method = "GET";
  redirect_info.new_url =
      GetSearchServerQueryURLWithNoQuery("/redirected.html");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 302 Found\r\nLocation: /redirected.html\r\n\r\n");
  prefetch_loader_client->OnReceiveRedirect(redirect_info, std::move(head));
  ASSERT_TRUE(prefetch_disconnected_future.Wait());

  // Now invoke `SetUpForwardingClient()`, which should immediately run the
  // scheduled `Fallback()` request against `search_url`.
  mojo::Remote<network::mojom::URLLoader> serving_loader;
  network::TestURLLoaderClient serving_client;
  std::move(serving_handler)
      .Run(serving_request, serving_loader.BindNewPipeAndPassReceiver(),
           serving_client.CreateRemote());

  serving_client.RunUntilComplete();
  EXPECT_FALSE(serving_client.has_received_redirect());
  EXPECT_EQ(net::OK, serving_client.completion_status().error_code);
  ASSERT_TRUE(serving_client.response_body().is_valid());
  std::string body;
  ASSERT_TRUE(mojo::BlockingCopyToString(serving_client.response_body_release(),
                                         &body));
  EXPECT_TRUE(body.contains("regular"));
  EXPECT_FALSE(body.contains("prefetch"));

  serving_loader.reset();
  serving_client.Unbind();
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);
}

// Test suite to check the PreloadingAttempt with prefetch_holdback.
class SearchNavigationPrefetchHoldbackBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchNavigationPrefetchHoldbackBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"},
          {"prefetch_holdback", "true"}}},
        {kSearchNavigationPrefetch, {{}}}};

    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  void SetUpOnMainThread() override {
    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();
    // Initialize PreloadingAttempt for the test suite.
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    attempt_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kOmniboxSearchPredictor);
    scoped_test_timer_ =
        std::make_unique<base::ScopedMockElapsedTimersForTest>();
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

  const content::test::PreloadingAttemptUkmEntryBuilder&
  attempt_entry_builder() {
    return *attempt_entry_builder_;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      attempt_entry_builder_;
  std::unique_ptr<base::ScopedMockElapsedTimersForTest> scoped_test_timer_;
};

IN_PROC_BROWSER_TEST_F(SearchNavigationPrefetchHoldbackBrowserTest,
                       NoPrefetchInsideHoldback) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  std::string search_terms = "terms of service";

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile())
      ->OnNavigationLikely(1, autocomplete_match,
                           NavigationPredictor::kUpOrDownArrowButton,
                           /*initiator_web_contents=*/nullptr,
                           /*target_web_contents=*/GetWebContents());

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  // Navigate.
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  {
    ukm::SourceId ukm_source_id =
        GetWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());

    // Check that we store one PreloadingAttempt for kOmniboxSearchPredictor in
    // case of Holdback.
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    // PreloadingAttempt should be under holdback and accurate_triggering should
    // be true.
    std::vector<UkmEntry> expected_attempt_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kHoldback,
            content::PreloadingTriggeringOutcome::kUnspecified,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true)};
    EXPECT_THAT(attempt_ukm_entries,
                testing::UnorderedElementsAreArray(expected_attempt_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               attempt_ukm_entries, expected_attempt_entries);
  }
}

class SearchNavigationPrefetchDefaultMatchBrowserTest
    : public testing::WithParamInterface<bool>,
      public SearchPrefetchBaseBrowserTest {
 public:
  SearchNavigationPrefetchDefaultMatchBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"}}}};
    std::vector<base::test::FeatureRef> disabled_features = {};

    if (OnlyAllowDefaultMatchPreloading()) {
      enabled_features.push_back(
          {{kSearchPrefetchOnlyAllowDefaultMatchPreloading}, {{}}});
    } else {
      disabled_features.push_back(
          kSearchPrefetchOnlyAllowDefaultMatchPreloading);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  bool OnlyAllowDefaultMatchPreloading() const { return GetParam(); }

  void SetUpOnMainThread() override {
    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SearchNavigationPrefetchDefaultMatchBrowserTest,
                         testing::Bool());

// Tests the case where the search suggestion does not match the omnibox
// default match. In this case, Chrome may run prefetching depending on the
// kSearchPrefetchOnlyAllowDefaultMatchPreloading flag.
IN_PROC_BROWSER_TEST_P(SearchNavigationPrefetchDefaultMatchBrowserTest,
                       NotDefaultMatch) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  std::string search_terms = "search";
  std::string user_input = "terms";
  AddNewSuggestionRule(user_input, {user_input, search_terms},
                       /*prefetch_index=*/1, /*prerender_index=*/-1);

  // Trigger an omnibox suggest fetch that does not have a prefetch hint.
  AutocompleteInput input(
      base::ASCIIToUTF16(user_input), metrics::OmniboxEventProto::BLANK,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  AutocompleteController* autocomplete_controller =
      location_bar->GetOmniboxController()->autocomplete_controller();

  InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                    input);

  ui_test_utils::WaitForAutocompleteDone(browser());
  EXPECT_TRUE(autocomplete_controller->done());

  GURL prefetch_url = GetSearchServerQueryURL(search_terms);
  GURL canonical_prefetch_url = GetCanonicalSearchURL(prefetch_url);

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_prefetch_url);

  if (OnlyAllowDefaultMatchPreloading()) {
    // The search suggestion doesn't match the default match, so it shouldn't be
    // prefetched.
    EXPECT_FALSE(prefetch_status.has_value());
  } else {
    // The search suggestion doesn't match the default match, but it should be
    // prefetched anyway.
    ASSERT_TRUE(prefetch_status.has_value());
    EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());
    WaitUntilStatusChangesTo(canonical_prefetch_url,
                             SearchPrefetchStatus::kComplete);
  }
}

class SearchNavigationPrefetchIncognitoBrowserTest
    : public SearchPrefetchBaseBrowserTest {
 public:
  SearchNavigationPrefetchIncognitoBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"}}},
        {
            kSearchNavigationPrefetch,
            {{"allow_incognito", "true"}},
        }};
    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  void SetUpOnMainThread() override {
    // Close normal browser and switch the test's browser instance to an
    // incognito instance.
    BrowserWindowInterface* const incognito =
        CreateIncognitoBrowser(browser()->GetProfile());
    CloseBrowserSynchronously(browser());
    SetBrowser(incognito);
    ASSERT_EQ(browser(), incognito);

    SearchPrefetchBaseBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(browser()->GetProfile()->IsOffTheRecord());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchNavigationPrefetchIncognitoBrowserTest,
                       NavigationPrefetchIsServedMouseDown) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(search_prefetch_service, nullptr);
  std::string search_terms = "terms of service";

  AutocompleteMatch autocomplete_match =
      CreateSearchSuggestionMatch(search_terms, search_terms, false);
  search_prefetch_service->OnNavigationLikely(
      1, autocomplete_match, NavigationPredictor::kMouseDown,
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetWebContents());

  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(autocomplete_match.destination_url),
      SearchPrefetchStatus::kComplete);

  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(autocomplete_match.destination_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), search_url));

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());

  auto inner_html =
      content::EvalJs(browser()->tab_strip_model()->GetActiveWebContents(),
                      "document.documentElement.innerHTML")
          .ExtractString();
  EXPECT_FALSE(inner_html.contains("regular"));
  EXPECT_TRUE(inner_html.contains("prefetch"));
}

class SearchKeepAliveRequestTrackerBrowserTest
    : public SearchPrefetchBaseBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  SearchKeepAliveRequestTrackerBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"}}},
        {
            kSearchPrefetchBeaconLogging,
            {{"search_prefetch_beacon_host", "search.com"}},
        }};
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam()) {
      enabled_features.push_back(
          {features::kKeepAliveReportBlockedByClient, {}});
    } else {
      disabled_features.push_back(features::kKeepAliveReportBlockedByClient);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(SearchKeepAliveRequestTrackerBrowserTest,
                       BasicPrefetchFunctionality) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kPrefetchStarted, 1);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  prefetch_status = search_prefetch_service->GetSearchPrefetchStatusForTesting(
      canonical_search_url);
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  content::RenderFrameHost* frame = GetWebContents()->GetPrimaryMainFrame();
  std::string js_template = R"(
      fetch("$1", { method: "POST", keepalive: true})
    )";
  GURL ack_url = GetSearchServerQueryURLWithNoQuery(
      "/ack?pf=" + kSuggestPrefetchParam.Get());
  EXPECT_TRUE(content::ExecJs(
      frame,
      base::ReplaceStringPlaceholders(js_template, {ack_url.spec()}, nullptr)));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto count_map = histogram_tester.GetTotalCountsForPrefix(
        "Omnibox.SearchPrefetch.KeepAliveRequestFinalStage");
    int num = count_map["Omnibox.SearchPrefetch.KeepAliveRequestFinalStage"];
    return num > 0;
  })) << "Timeout waiting keep alive loader finishes";
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.KeepAliveRequestFinalStage",
      content::KeepAliveRequestTracker::RequestStageType::kLoaderCompleted, 1);
}

IN_PROC_BROWSER_TEST_P(SearchKeepAliveRequestTrackerBrowserTest,
                       BlockedByClient) {
  base::HistogramTester histogram_tester;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) -> bool {
        if (params->url_request.url.path() == "/block-me") {
          params->client->OnComplete(
              network::URLLoaderCompletionStatus(net::ERR_BLOCKED_BY_CLIENT));
          return true;
        }
        return false;
      }));

  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";

  auto [prefetch_url, search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), search_url));

  GURL ack_url = GetSearchServerQueryURLWithNoQuery("/block-me");
  GURL ack_url_with_param =
      net::AppendQueryParameter(ack_url, "pf", kSuggestPrefetchParam.Get());

  content::RenderFrameHost* frame = GetWebContents()->GetPrimaryMainFrame();
  std::ignore = content::ExecJs(
      frame,
      base::StringPrintf("fetch('%s', {method: 'POST', keepalive: true})",
                         ack_url_with_param.spec().c_str()));

  const auto expected_stage =
      GetParam() ? content::KeepAliveRequestTracker::RequestStageType::
                       kRequestBlockedByClient
                 : content::KeepAliveRequestTracker::RequestStageType::
                       kLoaderCompleted;

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Omnibox.SearchPrefetch.KeepAliveRequestFinalStage",
               expected_stage) > 0;
  })) << "Timeout waiting keep alive loader finishes";

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.KeepAliveRequestFinalStage", expected_stage, 1);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SearchKeepAliveRequestTrackerBrowserTest,
                         ::testing::Bool());

// Test suite for `kSuppressPrefetchForUnsupportedSearchMode`.
class SearchPrefetchUnsupportedModeBrowserTest
    : public SearchPrefetchServiceEnabledBrowserTest {
 public:
  SearchPrefetchUnsupportedModeBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kSuppressPrefetchForUnsupportedSearchMode,
          {{"unsupported_search_prefetch_modes", "udm=50,foo=bar"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchUnsupportedModeBrowserTest,
                       UnsupportedModeFromURLNotPrefetched) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "search";
  AutocompleteMatch match =
      CreateSearchSuggestionMatch(search_terms, search_terms,
                                  /*prefetch_hint=*/true);
  match.destination_url =
      GetSearchServerQueryURL(std::string(search_terms) + "&udm=50");
  AutocompleteResult result;
  result.AppendMatches({match});

  search_prefetch_service->OnResultChanged(
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetWebContents(), result);

  GURL canonical_search_url;
  HasCanonicalPreloadingOmniboxSearchURL(match.destination_url,
                                         browser()->GetProfile(),
                                         &canonical_search_url, nullptr);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchUnsupportedModeBrowserTest,
                       AimSuggestionNotPrefetched) {
  SetDSEWithURL(
      GetSearchServerQueryURL(
          "{searchTerms}&{google:assistedQueryStats}{google:prefetchSource}"),
      true);
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "search";

  // Create an AIM suggestion.
  AutocompleteMatch match(nullptr, 0, false,
                          omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  match.destination_url = GetSearchServerQueryURL(search_terms);
  match.search_terms_args = std::make_unique<TemplateURLRef::SearchTermsArgs>(
      base::UTF8ToUTF16(search_terms));
  omnibox::SuggestTemplateInfo suggest_template;
  (*suggest_template.mutable_default_search_parameters())["udm"] = "50";
  match.suggest_template = suggest_template;
  AutocompleteResult result;
  result.AppendMatches({match});

  // This will trigger the prefetch check.
  search_prefetch_service->OnResultChanged(
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetWebContents(), result);

  // Check that no prefetch was started.
  GURL canonical_search_url;
  HasCanonicalPreloadingOmniboxSearchURL(match.destination_url,
                                         browser()->GetProfile(),
                                         &canonical_search_url, nullptr);
  auto prefetch_status =
      search_prefetch_service->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_FALSE(prefetch_status.has_value());
}

// Verifies that under the default feature configuration, a cached conventional
// search prefetch is never served to SHAQ, multimodal, or AIM SRP navigations,
// while still being served to a subsequent conventional SRP navigation.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       CachedPrefetchNotServedToUnsupportedModes) {
  base::HistogramTester histogram_tester;
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  auto [prefetch_url, conventional_search_url] =
      GetSearchPrefetchAndNonPrefetch(search_terms);
  GURL canonical_search_url = GetCanonicalSearchURL(prefetch_url);

  EXPECT_TRUE(search_prefetch_service->MaybePrefetchURL(prefetch_url,
                                                        GetWebContents()));
  WaitUntilStatusChangesTo(canonical_search_url,
                           SearchPrefetchStatus::kComplete);
  EXPECT_EQ(1u, search_server_request_count());

  const std::vector<std::string> unsupported_query_suffixes = {
      "&imgn=1&amc=1", "&cinpts=encoded_ctx&amc=1", "&aai=encoded_inputs",
      "&nem=143",      "&vsrid=encoded_req",        "&vsint=encoded_int",
      "&udm=50",
  };
  size_t expected_requests = 1u;
  for (const std::string& suffix : unsupported_query_suffixes) {
    GURL unsupported_url = GetSearchServerQueryURL(search_terms + suffix);
    ASSERT_TRUE(content::NavigateToURL(GetWebContents(), unsupported_url));
    ++expected_requests;
    EXPECT_EQ(expected_requests, search_server_request_count()) << suffix;
    EXPECT_EQ(unsupported_url.GetQuery(),
              search_server_requests().back().GetURL().GetQuery())
        << suffix;
    EXPECT_THAT(GetDocumentInnerHTML(), testing::HasSubstr("regular"))
        << suffix;
  }

  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kNotServedOtherReason,
      unsupported_query_suffixes.size());

  // The cached conventional prefetch should remain intact and serve a normal
  // search navigation for the same query.
  ASSERT_TRUE(
      content::NavigateToURL(GetWebContents(), conventional_search_url));
  EXPECT_EQ(expected_requests, search_server_request_count());
  EXPECT_THAT(GetDocumentInnerHTML(), testing::HasSubstr("prefetch"));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kServed, 1);

  // Navigating to an unsupported mode URL with no cached prefetch should log
  // kNoPrefetch rather than inflating kNotServedOtherReason.
  GURL uncached_imgn_url =
      GetSearchServerQueryURL("uncached_query&imgn=1&amc=1");
  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), uncached_imgn_url));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kNoPrefetch, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kNotServedOtherReason,
      unsupported_query_suffixes.size());
}

// Verifies that disk-cache alias serving also rejects unsupported
// SHAQ/multimodal/AIM query parameters.
IN_PROC_BROWSER_TEST_F(SearchPrefetchServiceEnabledBrowserTest,
                       DiskCacheRejectsUnsupportedModes) {
  auto* search_prefetch_service =
      SearchPrefetchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, search_prefetch_service);

  std::string search_terms = "prefetch_content";
  GURL prefetch_url = GetSearchServerQueryURL(search_terms + "&pf=cs");
  GURL conventional_url = GetSearchServerQueryURL(search_terms + "&oq=pre");
  GURL imgn_url = GetSearchServerQueryURL(search_terms + "&imgn=1&amc=1");

  AddCacheEntry(imgn_url, prefetch_url);
  EXPECT_FALSE(
      search_prefetch_service->TakePrefetchResponseFromDiskCache(imgn_url));

  AddCacheEntry(conventional_url, prefetch_url);
  EXPECT_TRUE(search_prefetch_service->TakePrefetchResponseFromDiskCache(
      conventional_url));
}
