// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/timer/elapsed_timer.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/cache_alias_search_prefetch_url_loader.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/field_trial_settings.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_request.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_preload_test_response_utils.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/streaming_search_prefetch_url_loader.h"
#include "chrome/browser/preloading/prerender/prerender_manager.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service_factory.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/preloading/search_preload/search_preload_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/page_load_metrics/browser/navigation_handle_user_data.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/page_load_metrics/browser/page_load_metrics_test_waiter.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_request_headers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#else
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace page_load_metrics {

class TestNavigationObserver : public content::WebContentsObserver {
 public:
  explicit TestNavigationObserver(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}
  ~TestNavigationObserver() override = default;

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (navigation_handle->HasCommitted()) {
      navigation_initiator_ =
          page_load_metrics::GetNavigationInitiator(*navigation_handle);

      // Note: This mirrors how
      // `PreloadServingMetricsPageLoadMetricsObserver` reads the flag: the
      // user data is absent unless the navigation was served by DSEv1 search
      // prefetch.
      auto* user_data =
          page_load_metrics::NavigationHandleUserData::GetForNavigationHandle(
              *navigation_handle);
      is_served_by_legacy_search_prefetch_ =
          user_data && user_data->is_served_by_legacy_search_prefetch();
    }
  }

  std::optional<page_load_metrics::NavigationInitiator> navigation_initiator()
      const {
    return navigation_initiator_;
  }

  bool is_served_by_legacy_search_prefetch() const {
    return is_served_by_legacy_search_prefetch_;
  }

 private:
  std::optional<page_load_metrics::NavigationInitiator> navigation_initiator_;
  bool is_served_by_legacy_search_prefetch_ = false;
};

}  // namespace page_load_metrics

namespace {

using UkmEntry = ukm::TestUkmRecorder::HumanReadableUkmEntry;
using ukm::builders::Preloading_Attempt;
using ukm::builders::Preloading_Prediction;
using ukm::builders::PrerenderPageLoad;
static const auto kMockElapsedTime =
    base::ScopedMockElapsedTimersForTest::kMockElapsedTime;

// Sets up testing context for the search preloading features: search prefetch
// and search prerender.
// These features are able to coordinate with the other: A prefetched result
// might be upgraded to prerender when needed (usually when service suggests
// clients to do so), and they share the prefetched response and other
// resources, so it is a unified test designed to test the interaction between
// these two features.
class SearchPreloadUnifiedBrowserTest : public PlatformBrowserTest,
                                        public SearchPreloadResponseController {
 public:
  SearchPreloadUnifiedBrowserTest()
      : prerender_helper_(base::BindRepeating(
            &SearchPreloadUnifiedBrowserTest::GetActiveWebContents,
            base::Unretained(this))) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {
            {kSearchPrefetchServicePrefetching,
             {{"max_attempts_per_caching_duration", "3"},
              {"cache_size", "1"},
              {"device_memory_threshold_MB", "0"}}},
        },
        /*disabled_features=*/{features::kDsePreload2});
  }

  void SetUp() override {
    prerender_helper().RegisterServerRequestMonitor(&search_engine_server_);
    PlatformBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");

    // Set up a generic server.
    embedded_test_server()->ServeFilesFromDirectory(
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA));
    ASSERT_TRUE(embedded_test_server()->Start());

    // Set up server for search engine.
    search_engine_server_.SetSSLConfig(
        net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
    search_engine_server_.RegisterRequestHandler(base::BindRepeating(
        &SearchPreloadUnifiedBrowserTest::HandleSearchRequest,
        base::Unretained(this)));
    ASSERT_TRUE(search_engine_server_.Start());

    TemplateURLService* model = TemplateURLServiceFactory::GetForProfile(
        chrome_test_utils::GetProfile(this));
    ASSERT_TRUE(model);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);
    ASSERT_TRUE(model->loaded());
    TemplateURLData data;
    data.SetShortName(kSearchDomain16);
    data.SetKeyword(data.short_name());
    data.SetURL(search_engine_server_
                    .GetURL(kSearchDomain,
                            "/search_page.html?q={searchTerms}&{google:"
                            "assistedQueryStats}{google:prefetchSource}"
                            "type=test")
                    .spec());
    data.suggestions_url =
        search_engine_server_.GetURL(kSearchDomain, "/?q={searchTerms}").spec();
    TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(template_url);
    model->SetUserSelectedDefaultSearchProvider(template_url);
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    attempt_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kDefaultSearchEngine);
    prediction_entry_builder_ =
        std::make_unique<content::test::PreloadingPredictionUkmEntryBuilder>(
            chrome_preloading_predictor::kDefaultSearchEngine);

    // Reset pointer position to avoid the pointer hover on the back button
    // that unintentionally triggers `kBackButtonHover` preloading, which may
    // cause flaky tests due to UKM mismatch.
    ResetPointerPosition();
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleSearchRequest(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().spec().find("favicon") != std::string::npos) {
      return nullptr;
    }

    if (request.GetURL().path() == "/beacon") {
      std::optional<std::string> cookie_header;
      if (auto it = request.headers.find(net::HttpRequestHeaders::kCookie);
          it != request.headers.end()) {
        cookie_header = it->second;
      }
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(&SearchPreloadUnifiedBrowserTest::OnBeaconReceived,
                         base::Unretained(this), std::move(cookie_header)));
      auto resp = std::make_unique<net::test_server::BasicHttpResponse>();
      resp->set_code(net::HttpStatusCode::HTTP_OK);
      return resp;
    }

    std::string content = R"(
      <html><body>
      PRERENDER: HI PREFETCH! \o/
      </body></html>
    )";
    base::StringPairs headers = {
        {"Content-Length", base::NumberToString(content.length())},
        {"content-type", "text/html"},
        {"No-Vary-Search", "params=(\"pf\" \"gs_lcrp\")"}};
    if (request.GetURL().spec().find("q=beacon_test") != std::string::npos) {
      headers.emplace_back("on-prefetch-activation", "/beacon");
    }
    bool is_invalid_response_body =
        request.GetURL().spec().find("invalid_content") != std::string::npos;

    net::HttpStatusCode code = net::HttpStatusCode::HTTP_OK;
    if (request.GetURL().spec().find("failed_terms") != std::string::npos) {
      code = net::HttpStatusCode::HTTP_SERVICE_UNAVAILABLE;
    }

    std::unique_ptr<net::test_server::HttpResponse> resp =
        CreateDeferrableResponse(code, headers,
                                 is_invalid_response_body ? "" : content);

    return resp;
  }

  void TearDownOnMainThread() override {
    ASSERT_TRUE(search_engine_server_.ShutdownAndWaitUntilComplete());
  }

  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

  const content::test::PreloadingAttemptUkmEntryBuilder&
  attempt_entry_builder() {
    return *attempt_entry_builder_;
  }

  const content::test::PreloadingPredictionUkmEntryBuilder&
  prediction_entry_builder() {
    return *prediction_entry_builder_;
  }

  SearchPrefetchURLLoader::RequestHandler CreatePrefetchRequestHandler(
      const network::ResourceRequest& request) {
    return search_prefetch_service_->TakePrefetchResponseFromMemoryCache(
        request);
  }

  SearchPrefetchURLLoader::RequestHandler CreatePrerenderRequestHandler(
      const network::ResourceRequest& request) {
    return search_prefetch_service_->MaybeCreateResponseReaderForPrerender(
        request);
  }

  network::ResourceRequest CreateServingRequest(const GURL& url) {
    network::ResourceRequest serving_request;
    serving_request.url = url;
    serving_request.method = "GET";
    serving_request.transition_type =
        ui::PageTransition::PAGE_TRANSITION_GENERATED |
        ui ::PageTransition::PAGE_TRANSITION_FROM_ADDRESS_BAR;
    return serving_request;
  }

 protected:
  enum class PrerenderHint { kEnabled, kDisabled };
  enum class PrefetchHint { kEnabled, kDisabled };
  enum class UrlType {
    // For URLs that will be used for a real navigation.
    kReal,
    // For URLs that will be used for prefetch requests.
    kPrefetch,
    // For URLs that will be used for prerender requests.
    kPrerender
  };

  void SetUpContext() {
    // Have SearchPrefetchService and PrerenderManager prepared.
    PrerenderManager::CreateForWebContents(GetActiveWebContents());
    prerender_manager_ =
        PrerenderManager::FromWebContents(GetActiveWebContents());
    ASSERT_TRUE(prerender_manager_);
    search_prefetch_service_ = SearchPrefetchServiceFactory::GetForProfile(
        chrome_test_utils::GetProfile(this));
    ASSERT_NE(nullptr, search_prefetch_service_);
  }

  GURL GetSearchUrl(const std::string& search_terms, UrlType url_type) {
    // $1: the search terms that will be retrieved.
    // $2: parameter for prefetch request. Should be &pf=cs if the url is
    // expected to declare itself as a prefetch request. Otherwise it should be
    // an empty string.
    std::string url_template = "/search_page.html?q=$1$2&type=test";
    bool attach_prefetch_flag;
    switch (url_type) {
      case UrlType::kReal:
      case UrlType::kPrerender:
        attach_prefetch_flag = false;
        break;
      case UrlType::kPrefetch:
        attach_prefetch_flag = true;
        break;
    }
    return search_engine_server_.GetURL(
        kSearchDomain,
        base::ReplaceStringPlaceholders(
            url_template, {search_terms, attach_prefetch_flag ? "&pf=cs" : ""},
            nullptr));
  }

  GURL GetCanonicalSearchURL(const GURL& prefetch_url) {
    GURL canonical_search_url;
    HasCanonicalPreloadingOmniboxSearchURL(prefetch_url,
                                           chrome_test_utils::GetProfile(this),
                                           &canonical_search_url);
    return canonical_search_url;
  }

  Profile* GetProfile() { return chrome_test_utils::GetProfile(this); }

  void ChangeAutocompleteResult(const std::string& original_query,
                                const std::string& search_terms,
                                PrerenderHint prerender_hint,
                                PrefetchHint prefetch_hint) {
    AutocompleteInput input(base::ASCIIToUTF16(original_query),
                            metrics::OmniboxEventProto::BLANK,
                            ChromeAutocompleteSchemeClassifier(
                                chrome_test_utils::GetProfile(this)));

    AutocompleteMatch autocomplete_match = CreateSearchSuggestionMatch(
        original_query, search_terms, prerender_hint, prefetch_hint);
    AutocompleteResult autocomplete_result;
    autocomplete_result.AppendMatches({autocomplete_match});
    search_prefetch_service()->OnResultChanged(
        /*initiator_web_contents=*/nullptr,
        /*target_web_contents=*/GetActiveWebContents(), autocomplete_result);
  }

  void WaitUntilStatusChangesTo(
      const GURL& canonical_search_url,
      std::vector<SearchPrefetchStatus> acceptable_status) {
    while (true) {
      std::optional<SearchPrefetchStatus> current_status =
          search_prefetch_service()->GetSearchPrefetchStatusForTesting(
              canonical_search_url);
      if (current_status &&
          std::ranges::contains(acceptable_status, current_status.value())) {
        break;
      }
      if (!current_status && acceptable_status.empty()) {
        break;
      }

      base::RunLoop run_loop;
      run_loop.RunUntilIdle();
    }
  }

  // `WaitEvent::kLoadStopped` is the default value for a
  // TestNavigationObserver. Pass another event type to not wait until it
  // finishes loading.
  void NavigateToPrerenderedResult(
      const GURL& expected_prerender_url,
      content::TestNavigationObserver::WaitEvent wait_event =
          content::TestNavigationObserver::WaitEvent::kLoadStopped) {
    content::TestNavigationObserver observer(GetActiveWebContents());
    observer.set_wait_event(wait_event);
    prerender_helper().NavigatePrimaryPageAsync(
        expected_prerender_url,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                  ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
    observer.Wait();
  }

  content::test::PrerenderTestHelper& prerender_helper() {
    return prerender_helper_;
  }

  PrerenderManager* prerender_manager() { return prerender_manager_; }

  SearchPrefetchService* search_prefetch_service() {
    return search_prefetch_service_;
  }

  void OnBeaconReceived(std::optional<std::string> cookie_header) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    beacon_received_ = true;
    beacon_cookie_header_ = std::move(cookie_header);
    if (beacon_callback_) {
      std::move(beacon_callback_).Run();
    }
  }

  bool beacon_received() const { return beacon_received_; }

  const std::optional<std::string>& beacon_cookie_header() const {
    return beacon_cookie_header_;
  }

  void WaitForActivationBeacon() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (beacon_received_) {
      return;
    }
    base::RunLoop run_loop;
    beacon_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void ShutDownSearchServer() {
    ASSERT_TRUE(search_engine_server_.ShutdownAndWaitUntilComplete());
  }

  // Similar to UkmRecorder::GetMergedEntriesByName(), but returned map is keyed
  // by source URL.
  std::map<GURL, ukm::mojom::UkmEntryPtr> GetMergedUkmEntries(
      const std::string& entry_name) {
    auto entries = test_ukm_recorder()->GetMergedEntriesByName(entry_name);
    std::map<GURL, ukm::mojom::UkmEntryPtr> result;
    for (auto& kv : entries) {
      const ukm::mojom::UkmEntry* entry = kv.second.get();
      const ukm::UkmSource* source =
          test_ukm_recorder()->GetSourceForSourceId(entry->source_id);
      if (!source) {
        continue;
      }
      EXPECT_TRUE(source->url().is_valid());
      result.emplace(source->url(), std::move(kv.second));
    }
    return result;
  }

#if !BUILDFLAG(IS_ANDROID)
  // Helper method to prepare autocomplete context and trigger
  // prerender/prefetch
  void PrepareAutocompleteContextAndTrigger(
      LocationBar* location_bar,
      const std::string& prerender_query) {
    // Prepare some context.
    AutocompleteInput input(
        base::ASCIIToUTF16(prerender_query), metrics::OmniboxEventProto::BLANK,
        ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
    AutocompleteController* autocomplete_controller =
        location_bar->GetOmniboxController()->autocomplete_controller();

    // Trigger prerender and prefetch.
    InitializeAutocompleteControllerWithExtendedTimer(autocomplete_controller,
                                                      input);
    ui_test_utils::WaitForAutocompleteDone(browser());
  }
#endif  // !BUILDFLAG(IS_ANDROID)

 private:
  void ResetPointerPosition() {
#if !BUILDFLAG(IS_ANDROID)
    content::WebContents* contents = GetActiveWebContents();
    content::InputEventAckWaiter waiter(
        contents->GetPrimaryMainFrame()->GetRenderWidgetHost(),
        blink::WebInputEvent::Type::kMouseMove);
    SimulateMouseEvent(contents, blink::WebMouseEvent::Type::kMouseMove,
                       blink::WebMouseEvent::Button::kNoButton,
                       gfx::Point(0, 0));
    waiter.Wait();
#else
    // TODO(crbug.com/339718083): Simulate |WebGestureEvent| to make this
    // function work for Android.
#endif  // !BUILDFLAG(IS_ANDROID)
  }

  AutocompleteMatch CreateSearchSuggestionMatch(
      const std::string& original_query,
      const std::string& search_terms,
      PrerenderHint prerender_hint,
      PrefetchHint prefetch_hint) {
    AutocompleteMatch match;
    match.search_terms_args = std::make_unique<TemplateURLRef::SearchTermsArgs>(
        base::UTF8ToUTF16(search_terms));
    match.search_terms_args->original_query = base::UTF8ToUTF16(original_query);
    match.destination_url = GetSearchUrl(search_terms, UrlType::kReal);
    match.keyword = base::UTF8ToUTF16(original_query);
    if (prerender_hint == PrerenderHint::kEnabled) {
      match.RecordAdditionalInfo("should_prerender", "true");
    }
    if (prefetch_hint == PrefetchHint::kEnabled) {
      match.RecordAdditionalInfo("should_prefetch", "true");
    }
    match.allowed_to_be_default_match = true;
    return match;
  }

  constexpr static char kSearchDomain[] = "a.test";
  constexpr static char16_t kSearchDomain16[] = u"a.test";
  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  base::ScopedMockElapsedTimersForTest scoped_test_timer_;
  raw_ptr<PrerenderManager, AcrossTasksDanglingUntriaged> prerender_manager_ =
      nullptr;
  raw_ptr<SearchPrefetchService, AcrossTasksDanglingUntriaged>
      search_prefetch_service_ = nullptr;
  net::test_server::EmbeddedTestServer search_engine_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTPS};

  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      attempt_entry_builder_;
  std::unique_ptr<content::test::PreloadingPredictionUkmEntryBuilder>
      prediction_entry_builder_;

  content::test::PrerenderTestHelper prerender_helper_;
  bool beacon_received_ = false;
  std::optional<std::string> beacon_cookie_header_;
  base::OnceClosure beacon_callback_;

  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that the SearchSuggestionService can trigger prerendering after the
// corresponding prefetch request succeeds.
// TODO(crbug.com/40943413): enable the flaky test.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_PrerenderHintReceivedBeforeSucceed \
  DISABLED_PrerenderHintReceivedBeforeSucceed
#else
#define MAYBE_PrerenderHintReceivedBeforeSucceed \
  PrerenderHintReceivedBeforeSucceed
#endif
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       MAYBE_PrerenderHintReceivedBeforeSucceed) {
  SearchPrefetchServiceFactory::GetForProfile(chrome_test_utils::GetProfile(this));
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // Snapshot those samples recorded before the main test.
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2", 1);

  std::string search_query = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint expected_prerender_url, and prerendering
  // for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2.Prerender",
      SearchPrefetchServingReason::kServed, 1);

  // Prefetch should be triggered as well.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  // No prerender requests went through network, so there should be only one
  // request and it is with the prefetch flag attached.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  // On prerender activation, `URLLoaderRequestInterceptor` would not be called,
  // so no more sample should be recorded.
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2", 1);
  {
    // Check that we store one entry corresponding to the prerender prediction
    // and attempt with prefetch hints.
    ukm::SourceId ukm_source_id = activation_observer.next_page_ukm_source_id();
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    auto prediction_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Prediction::kEntryName,
        content::test::GetPreloadingPredictionUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 2u);
    EXPECT_EQ(prediction_ukm_entries.size(), 2u);

    // Prerender should succeed and should be used for the next navigation.
    std::vector<UkmEntry> expected_prediction_entries = {
        prediction_entry_builder().BuildEntry(ukm_source_id,
                                              /*confidence=*/80,
                                              /*accurate_prediction=*/true),
        std::make_unique<content::test::PreloadingPredictionUkmEntryBuilder>(
            chrome_preloading_predictor::kOmniboxSearchSuggestDefaultMatch)
            ->BuildEntry(ukm_source_id,
                         /*confidence=*/80,
                         /*accurate_prediction=*/true),
    };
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
            ukm_source_id, content::PreloadingType::kPrerender,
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
    EXPECT_THAT(prediction_ukm_entries,
                testing::UnorderedElementsAreArray(expected_prediction_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(
               prediction_ukm_entries, expected_prediction_entries);
  }

  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

  auto entries = GetMergedUkmEntries(PrerenderPageLoad::kEntryName);
  EXPECT_EQ(entries.size(), 1u);

  const ukm::mojom::UkmEntry* prerendered_page_entry =
      entries[expected_prerender_url].get();
  ASSERT_TRUE(prerendered_page_entry);
  test_ukm_recorder()->ExpectEntryMetric(
      prerendered_page_entry, PrerenderPageLoad::kWasPrerenderedName, 1);
  test_ukm_recorder()->ExpectEntryMetric(
      prerendered_page_entry, PrerenderPageLoad::kNavigation_PageTransitionName,
      ui::PAGE_TRANSITION_GENERATED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
}

// Tests that the SearchSuggestionService can trigger prerendering if it
// receives prerender hints after the previous prefetch request succeeds.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrerenderHintReceivedAfterSucceed) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Wait until prefetch request succeeds.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(expected_prefetch_url),
      {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});
  std::string search_query_2 = "prer";
  ChangeAutocompleteResult(search_query_2, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint `expected_prefetch_url`, and
  // prerendering for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  // No prerender requests went through network, so there should be only one
  // request and it is with the prefetch flag attached.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

  // Activate.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);
  {
    ukm::SourceId ukm_source_id = activation_observer.next_page_ukm_source_id();
    auto ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(ukm_entries.size(), 3u);

    // Prerender should succeed and should be used for the next navigation.
    std::vector<UkmEntry> expected_entries = {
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
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrerender,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
    };
    EXPECT_THAT(ukm_entries,
                testing::UnorderedElementsAreArray(expected_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(ukm_entries,
                                                             expected_entries);
  }

  // No prerender requests went through network.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

  auto entries = GetMergedUkmEntries(PrerenderPageLoad::kEntryName);
  EXPECT_EQ(entries.size(), 1u);

  const ukm::mojom::UkmEntry* prerendered_page_entry =
      entries[expected_prerender_url].get();
  ASSERT_TRUE(prerendered_page_entry);
  test_ukm_recorder()->ExpectEntryMetric(
      prerendered_page_entry, PrerenderPageLoad::kWasPrerenderedName, 1);
  test_ukm_recorder()->ExpectEntryMetric(
      prerendered_page_entry, PrerenderPageLoad::kNavigation_PageTransitionName,
      ui::PAGE_TRANSITION_GENERATED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
}

// Tests that the SearchSuggestionService will not trigger prerender if the
// prefetch failed.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       FailedPrefetchCannotBeUpgraded) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "fail";
  std::string prerender_query = "failed_terms";

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // Prefetch should be triggered, and the prefetch request should fail.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(
              GetSearchUrl(prerender_query, UrlType::kPrerender)));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(GetSearchUrl(prerender_query, UrlType::kPrerender)),
      {SearchPrefetchStatus::kRequestFailed});

  EXPECT_FALSE(prerender_manager()->HasSearchResultPagePrerendered());

  auto entries = GetMergedUkmEntries(PrerenderPageLoad::kEntryName);
  EXPECT_EQ(entries.size(), 0u);
}

// Tests that the SearchSuggestionService will not trigger prerender if the
// suggestions changes before SearchSuggestionService receives a servable
// response.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       SuggestionChangeBeforeStartPrerender) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);

  // 1. Type the first query.
  std::string search_query_1 = "hang";
  std::string prerender_query_1 = "hang_response";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query_1, UrlType::kPrefetch);
  ChangeAutocompleteResult(search_query_1, prerender_query_1,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // 2. Prefetch should be triggered.
  auto prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url),
                           {SearchPrefetchStatus::kCanBeServed});

  // 3. Type a different query which results in different suggestions.
  std::string search_query_2 = "pre";
  ChangeAutocompleteResult(search_query_2, search_query_2,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // 4. The old prefetch should not be cancelled.
  prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(
              GetSearchUrl(prerender_query_1, UrlType::kPrerender)));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(GetSearchUrl(
                               prerender_query_1, UrlType::kPrerender)),
                           {SearchPrefetchStatus::kCanBeServed});

  EXPECT_FALSE(prerender_manager()->HasSearchResultPagePrerendered());

  auto entries = GetMergedUkmEntries(PrerenderPageLoad::kEntryName);
  EXPECT_EQ(entries.size(), 0u);
}

// Tests the activated prerendered page records navigation timings correctly.
// Though the prerender happens before the activation navigation, the timings
// should not be a negative value, so that the activated page can measure the
// timing correctly.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       SetLoaderTimeCorrectly) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // 2. Wait until prefetch completed.
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url),
                           {SearchPrefetchStatus::kComplete});

  // 3. Type a longer one.
  std::string search_query_2 = "preren";
  ChangeAutocompleteResult(search_query_2, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  // 4. Activate.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();

  // Check the response time is non-negative.
  std::string script =
      "window.performance.timing."
      "responseEnd - window.performance.timing.responseStart";
  EXPECT_LE(0, content::EvalJs(GetActiveWebContents(), script));

  // Check the response start is after (or the same as) request start.
  script =
      "window.performance.timing."
      "responseStart - window.performance.timing.requestStart";
  EXPECT_LE(0, content::EvalJs(GetActiveWebContents(), script));

  // Check request start is after (or the same as) navigation start.
  script =
      "window.performance.timing."
      "requestStart - window.performance.timing.navigationStart";
  EXPECT_LE(0, content::EvalJs(GetActiveWebContents(), script));
}

// Tests that prerender fails as well if the prefetch response that prerender
// uses fails.
// TODO(crbug.com/351753962): Fix flakiness and re-enable.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_NavigationFailsAfterPrefetchServedTheResponse \
  DISABLED_NavigationFailsAfterPrefetchServedTheResponse
#else
#define MAYBE_NavigationFailsAfterPrefetchServedTheResponse \
  NavigationFailsAfterPrefetchServedTheResponse
#endif
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       MAYBE_NavigationFailsAfterPrefetchServedTheResponse) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");

  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  set_service_deferral_type(SearchPreloadTestResponseDeferralType::kDeferBody);
  SetUpContext();

  // 1. Type the first query.
  std::string search_query_1 = "invalid";
  std::string prerender_query_1 = "invalid_content";

  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query_1, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query_1, UrlType::kPrerender);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  ChangeAutocompleteResult(search_query_1, prerender_query_1,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // 2. Prefetch and prerender should be triggered.
  registry_observer.WaitForTrigger(expected_prerender_url);

  auto prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));

  // 3. Make the prerender fail to read the response body by sending "Finish"
  // signal before sending content body.
  DispatchDelayedResponseTask();
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);

  // 4. The prerender will be destroyed because of the failing request.
  prerender_observer.WaitForDestroyed();

  // Navigate away to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kNavigatedUrl));

  {
    ukm::SourceId ukm_source_id =
        GetActiveWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    auto ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(ukm_entries.size(), 2u);

    // DispatchDelayedResponseTask will dispatch
    // StreamingSearchPrefetchURLLoader::OnComplete(), which in turn calls
    // SearchPrefetchRequest::ErrorEncountered() resulting in prerender
    // cancelling with status 1001 i.e., => PrerenderFinalStatus::kDestroyed.
    std::vector<UkmEntry> expected_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrerender,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kFailure,
            static_cast<content::PreloadingFailureReason>(1001),
            /*accurate=*/false),
    };
    EXPECT_THAT(ukm_entries,
                testing::UnorderedElementsAreArray(expected_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(ukm_entries,
                                                             expected_entries);
  }

  // Prerender should not retry the request.
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));

  auto entries = GetMergedUkmEntries(PrerenderPageLoad::kEntryName);
  EXPECT_EQ(entries.size(), 0u);
}

// Tests the prerender works well when running in the
// `StreamingSearchPrefetchURLLoader::serving_from_data_` mode, even if the
// server is slow.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest, ChunkedResponseBody) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferChunkedResponseBody);

  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");

  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // 1. Type the first query.
  std::string search_query = "prer";
  std::string prerender_query = "prerender";

  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  ChangeAutocompleteResult(search_query.substr(0, search_query.size() - 1),
                           prerender_query, PrerenderHint::kDisabled,
                           PrefetchHint::kEnabled);

  // 2. Trigger prefetch and serve the first part of response body.
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url),
                           {SearchPrefetchStatus::kCanBeServed});
  DispatchDelayedResponseTask();

  // 3. Trigger prerender.
  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);

  // 4. Activate the prerendered page.
  NavigateToPrerenderedResult(
      expected_prerender_url,
      content::TestNavigationObserver::WaitEvent::kNavigationFinished);

  // To commit a navigation, we only need a valid header. So the prerendering
  // navigation is ready for activation.
  prerender_observer.WaitForActivation();

  DispatchDelayedResponseTask();
  content::WaitForLoadStop(GetActiveWebContents());

  // Prerender should not retry the request.
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
}

#if BUILDFLAG(IS_ANDROID)
// Verifies that prerender activation succeeds when
// `ContentSettingsType::REQUEST_DESKTOP_SITE` is explicitly allowed for the
// search URL (which triggers a User-Agent override on Android).
//
// Regression test for crbug.com/590448781.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       ActivateWithRequestDesktopSite) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(content_settings);
  content_settings->SetContentSettingDefaultScope(
      expected_prerender_url, expected_prerender_url,
      ContentSettingsType::REQUEST_DESKTOP_SITE, CONTENT_SETTING_ALLOW);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);

  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();

  content::NavigationEntry* committed_entry =
      GetActiveWebContents()->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(committed_entry);
  EXPECT_EQ(base::FeatureList::IsEnabled(
                features::kPreloadingRespectUserAgentOverride),
            committed_entry->GetIsOverridingUserAgent());
}
#endif  // BUILDFLAG(IS_ANDROID)

// Tests prerender is cancelled after SearchPrefetchService cancels prefetch
// requests.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest, DoNotRefetchSameTerms) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // 2. Prefetch and prerender should be triggered, and chrome is waiting for
  // the body.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  // 3. Type a different query which results in the same suggestion.
  std::string search_query_2 = "prer";
  ChangeAutocompleteResult(search_query_2, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // 4. Do not prefetch/prerender again.
  prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  // Navigate away to flush the metrics.
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kNavigatedUrl));
  {
    // Check that we log the correct PreloadingEligibility metrics.
    auto ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(ukm_entries.size(), 4u);

    ukm::SourceId ukm_source_id =
        GetActiveWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
    std::vector<UkmEntry> expected_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kReady,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrerender,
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
            content::PreloadingTriggeringOutcome::kDuplicate,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrerender,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kDuplicate,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/false),
    };
    EXPECT_THAT(ukm_entries,
                testing::UnorderedElementsAreArray(expected_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(ukm_entries,
                                                             expected_entries);
  }

  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchEligibilityReason2.SuggestionPrefetch",
      SearchPrefetchEligibilityReason::kAttemptedQueryRecently, 1);
}

class HoldbackSearchPreloadUnifiedBrowserTest
    : public SearchPreloadUnifiedBrowserTest {
 public:
  HoldbackSearchPreloadUnifiedBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {
            {kSearchPrefetchServicePrefetching,
             {{"max_attempts_per_caching_duration", "3"},
              {"cache_size", "4"},
              {"device_memory_threshold_MB", "0"}}},
        },
        {features::kDsePreload2});
    preloading_config_override_.SetHoldback(
        content::PreloadingType::kPrerender,
        chrome_preloading_predictor::kDefaultSearchEngine, true);
  }

  ~HoldbackSearchPreloadUnifiedBrowserTest() override = default;

  void RunTest() {
    base::HistogramTester histogram_tester;
    const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
    ASSERT_TRUE(GetActiveWebContents());
    ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
    SetUpContext();

    std::string search_query_1 = "pre";
    std::string prerender_query = "prerender";
    GURL expected_prefetch_url =
        GetSearchUrl(prerender_query, UrlType::kPrefetch);
    GURL expected_prerender_url =
        GetSearchUrl(prerender_query, UrlType::kPrerender);
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetActiveWebContents());

    ChangeAutocompleteResult(search_query_1, prerender_query,
                             PrerenderHint::kDisabled, PrefetchHint::kEnabled);

    // Wait until prefetch request succeeds.
    std::optional<SearchPrefetchStatus> prefetch_status =
        search_prefetch_service()->GetSearchPrefetchStatusForTesting(
            GetCanonicalSearchURL(expected_prefetch_url));
    EXPECT_TRUE(prefetch_status.has_value());
    WaitUntilStatusChangesTo(
        GetCanonicalSearchURL(expected_prefetch_url),
        {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});
    std::string search_query_2 = "prer";
    ChangeAutocompleteResult(search_query_2, prerender_query,
                             PrerenderHint::kEnabled, PrefetchHint::kEnabled);

    // The suggestion service should hint `expected_prefetch_url`, and
    // prerendering for this url should start.
    registry_observer.WaitForTrigger(expected_prerender_url);

    // Navigate to flush the metrics.
    content::NavigationHandleObserver activation_observer(
        GetActiveWebContents(), expected_prerender_url);
    ASSERT_TRUE(
        content::NavigateToURL(GetActiveWebContents(), expected_prerender_url));
    {
      ukm::SourceId ukm_source_id =
          activation_observer.next_page_ukm_source_id();
      auto ukm_entries = test_ukm_recorder()->GetEntries(
          Preloading_Attempt::kEntryName,
          content::test::GetPreloadingAttemptUkmMetrics());
      EXPECT_EQ(ukm_entries.size(), 3u);

      // Prerender should be under holdback and not succeed.
      std::vector<UkmEntry> expected_entries = {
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
          attempt_entry_builder().BuildEntry(
              ukm_source_id, content::PreloadingType::kPrerender,
              content::PreloadingEligibility::kEligible,
              content::PreloadingHoldbackStatus::kHoldback,
              content::PreloadingTriggeringOutcome::kUnspecified,
              content::PreloadingFailureReason::kUnspecified,
              /*accurate=*/true),
      };
      EXPECT_THAT(ukm_entries,
                  testing::UnorderedElementsAreArray(expected_entries))
          << content::test::ActualVsExpectedUkmEntriesToString(
                 ukm_entries, expected_entries);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  content::test::PreloadingConfigOverride preloading_config_override_;
};

// Tests that we log correct metrics for Prerender holdback in case of Search
// Prerender.
IN_PROC_BROWSER_TEST_F(HoldbackSearchPreloadUnifiedBrowserTest,
                       PrerenderDSEHoldbackTest) {
  RunTest();
}

// Disables BFCache for testing back forward navigation can reuse the HTTP
// Cache.
class HTTPCacheSearchPreloadUnifiedBrowserTest
    : public testing::WithParamInterface<bool>,
      public SearchPreloadUnifiedBrowserTest {
 public:
  HTTPCacheSearchPreloadUnifiedBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "4"},
          {"device_memory_threshold_MB", "0"}}}};
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kDsePreload2};
    if (GetParam()) {
      enabled_features.emplace_back(base::test::FeatureRefAndParams(
          kSearchPrefetchWithNoVarySearchDiskCache, {}));
      enabled_features.emplace_back(base::test::FeatureRefAndParams(
          net::features::kHttpCacheNoVarySearch, {{"max_entries", "10"}}));
    } else {
      disabled_features.push_back(kSearchPrefetchWithNoVarySearchDiskCache);
      disabled_features.push_back(net::features::kHttpCacheNoVarySearch);
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

#if BUILDFLAG(IS_ANDROID)
  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    SearchPreloadUnifiedBrowserTest::SetUpDefaultCommandLine(command_line);
    // TODO(crbug.com/586997613): Without the offline indicator, which resizes
    // the page when it appears, the first contentful paint of an activated
    // prerender is sometimes never reported and these tests time out. Stop
    // removing the switch once that is fixed.
    command_line->RemoveSwitch(
        switches::kForceOnlineConnectionStateForIndicator);
  }
#endif

  void SetUpOnMainThread() override {
    // Disable back/forward cache to ensure that it doesn't get preserved in the
    // back/forward cache.
    content::DisableBackForwardCacheForTesting(
        GetActiveWebContents(),
        content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
    SearchPreloadUnifiedBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         HTTPCacheSearchPreloadUnifiedBrowserTest,
                         testing::Bool());

// Test back or forward navigations can use the HTTP Cache.
// TODO(crbug.com/586997613): Re-enable on Android once prerender activation
// first contentful paint flakiness is resolved.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_BackwardHitHttpCache DISABLED_BackwardHitHttpCache
#else
#define MAYBE_BackwardHitHttpCache BackwardHitHttpCache
#endif
IN_PROC_BROWSER_TEST_P(HTTPCacheSearchPreloadUnifiedBrowserTest,
                       MAYBE_BackwardHitHttpCache) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  std::string search_query_1 = "pre";
  std::string prerender_query_1 = "prerender";
  GURL expected_prefetch_url_1 =
      GetSearchUrl(prerender_query_1, UrlType::kPrefetch);
  GURL expected_prerender_url_1 =
      GetSearchUrl(prerender_query_1, UrlType::kPrerender);
  auto trigger_and_activate = [&](const std::string& search_query,
                                  const std::string& prerender_query) {
    GURL expected_prefetch_url =
        GetSearchUrl(prerender_query, UrlType::kPrefetch);
    GURL expected_prerender_url =
        GetSearchUrl(prerender_query, UrlType::kPrerender);
    ChangeAutocompleteResult(search_query, prerender_query,
                             PrerenderHint::kEnabled, PrefetchHint::kEnabled);
    WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                             {SearchPrefetchStatus::kCanBeServed});
    registry_observer.WaitForTrigger(expected_prerender_url);
    // No prerender requests went through network, so there should be only one
    // request and it is with the prefetch flag attached.
    EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
    EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

    // Activate.
    content::test::PrerenderHostObserver prerender_observer(
        *GetActiveWebContents(), expected_prerender_url);
    page_load_metrics::PageLoadMetricsTestWaiter waiter(GetActiveWebContents());
    waiter.AddPageExpectation(page_load_metrics::PageLoadMetricsTestWaiter::
                                  TimingField::kFirstContentfulPaint);
    NavigateToPrerenderedResult(expected_prerender_url);
    prerender_observer.WaitForActivation();
    waiter.Wait();

    // No prerender requests went through network.
    EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
    EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  };

  trigger_and_activate(search_query_1, prerender_query_1);
  // Trigger another preloading attempt and navigate to that page.
  trigger_and_activate("pref", "prefetch");

  // Navigate back. Chrome is supposed to read the response from the cache,
  // instead of sending another request.
  page_load_metrics::PageLoadMetricsTestWaiter back_load_waiter(
      GetActiveWebContents());
  back_load_waiter.AddPageExpectation(
      page_load_metrics::PageLoadMetricsTestWaiter::TimingField::
          kFirstContentfulPaint);
  GetActiveWebContents()->GetController().GoBack();
  back_load_waiter.Wait();
  EXPECT_EQ(expected_prerender_url_1,
            GetActiveWebContents()->GetLastCommittedURL());
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url_1));
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url_1));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.CacheAliasFallbackReason",
      CacheAliasSearchPrefetchURLLoader::FallbackReason::kNoFallback, 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPrefetch.CacheAliasElapsedTimeToFallback", 0);
  histogram_tester.ExpectUniqueSample(
      "PreloadServingMetrics.UsedInstantLoad.InitiatedByBackward.ToAll",
      1 /* kPrefetch */, 0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadAll",
      3);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadNone",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadNoneButDiskCache",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrefetch",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrerender",
      2);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByBackward.ToAll."
      "InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByBackward.ToAll."
      "InstantLoadNone",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByBackward.ToAll."
      "InstantLoadNoneButDiskCache",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByBackward.ToAll."
      "InstantLoadPrefetch",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByBackward.ToAll."
      "InstantLoadPrerender",
      0);
}

// Tests the started prerender is destroyed after prefetch request expired.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrerenderGetDestroyedAfterPrefetchExpired) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // Trigger prerender and prefetch.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  std::string search_query = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  auto prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  ASSERT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(SearchPrefetchStatus::kCanBeServed, prefetch_status.value());

  // Fire the timer to make all prefetch requests expire.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  search_prefetch_service()->FireAllExpiryTimerForTesting();
  prerender_observer.WaitForDestroyed();
  prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_FALSE(prefetch_status.has_value());

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kCanBeServed, 1);
}

// TODO(https://cubug.com/1282624): This test should run on Android after we're
// able to interact with Android UI.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest, TriggerAndActivate) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  // 2. Prepare some context and trigger prerender/prefetch.
  PrepareAutocompleteContextAndTrigger(location_bar, prerender_query);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2.Prerender",
      SearchPrefetchServingReason::kServed, 1);

  // 4. Click and activate.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();
  prerender_observer.WaitForActivation();
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
}

// Tests the metrics for analyzing the unideal scenario that prerender fails
// after taking response away. Without prerender, these prefetches could have
// helped improve the performance of loading SRPs, so it is necessary to
// understand the percentage of failing ones.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrerenderFailAfterResponseServed) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  GURL expected_real_url = GetSearchUrl(prerender_query, UrlType::kReal);
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  // 2. Prepare some context and trigger prerender/prefetch.
  PrepareAutocompleteContextAndTrigger(location_bar, prerender_query);
  ChangeAutocompleteResult(prerender_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2.Prerender",
      SearchPrefetchServingReason::kServed, 1);

  // 4. Fail the prerender.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  content::PrerenderHostId host_id =
      prerender_helper().GetHostForUrl(expected_prerender_url);
  ASSERT_TRUE(host_id);
  prerender_helper().CancelPrerenderedPage(host_id);
  prerender_observer.WaitForDestroyed();
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

  // 5. Click the result.
  content::TestNavigationObserver navigation_observer(GetActiveWebContents(),
                                                      1);
  location_bar->GetOmniboxController()->edit_model()->OpenCurrentSelection();
  navigation_observer.Wait();
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPrefetch.PrefetchServingReason2",
      SearchPrefetchServingReason::kServed, 1);

  // 6. Fire the timer to make all prefetch requests expire
  search_prefetch_service()->FireAllExpiryTimerForTesting();
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests prerender is not cancelled after SearchPrefetchService cancels prefetch
// requests.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       SuggestionChangeAfterStartPrerender) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query_1 = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query_1, UrlType::kPrerender);
  GURL canonical_search_url = GetCanonicalSearchURL(expected_prerender_url);
  ChangeAutocompleteResult(search_query_1, prerender_query_1,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // 2. Prefetch and prerender should be triggered.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          canonical_search_url);
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchServingReason2.Prerender",
      SearchPrefetchServingReason::kServed, 1);

  // 3. Type a different query which results in different suggestions.
  std::string search_query_2 = "pre";
  ChangeAutocompleteResult(search_query_2, search_query_2,
                           PrerenderHint::kDisabled, PrefetchHint::kDisabled);

  // 4. Navigate to the initial prerender.
  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();
  {
    ukm::SourceId ukm_source_id = activation_observer.next_page_ukm_source_id();
    auto ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(ukm_entries.size(), 2u);

    // Prerender should be used for the next navigation as it won't be cancelled
    // when suggestions change.
    std::vector<UkmEntry> expected_entries = {
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrefetch,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
        attempt_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrerender,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
    };
    EXPECT_THAT(ukm_entries,
                testing::UnorderedElementsAreArray(expected_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(ukm_entries,
                                                             expected_entries);
  }
}

// Used by SearchPreloadUnifiedFallbackBrowserTest and
// NoCancelSearchPreloadUnifiedFallbackBrowserTest to check the streaming
// loader's status. Since the result can be set upon Mojo disconnection, we have
// to wait until it to be reported.
void CheckCorrectForwardingResultMetric(
    base::HistogramTester& histogram_tester,
    StreamingSearchPrefetchURLLoader::ForwardingResult result,
    int count) {
  while (true) {
    int num = histogram_tester.GetBucketCount(
        "Omnibox.SearchPreload.ForwardingResult.WasServedToPrerender", result);
    if (num >= count) {
      break;
    }
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPreload.ForwardingResult.WasServedToPrerender", result,
      count);
}

// Tests cancelling prerenders should not delete the prefetched responses.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrefetchSucceedAfterPrerenderFailed) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(expected_prerender_url),
      {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});

  // 2. Prefetch and prerender should be triggered, and chrome is waiting for
  // the body.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  // 3. Cancel the prerenders
  content::PrerenderHostId host_id =
      prerender_helper().GetHostForUrl(expected_prerender_url);
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), host_id);
  // Ensure kCompleted is recorded.
  prerender_helper().WaitForPrerenderLoadCompletion(host_id);
  prerender_helper().CancelPrerenderedPage(host_id);
  prerender_observer.WaitForDestroyed();

  // 4. Prefetch should still exist.
  prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());

  base::RunLoop run_loop;
  search_prefetch_service()->SetLoaderDestructionCallbackForTesting(
      GetCanonicalSearchURL(expected_prerender_url), run_loop.QuitClosure());
  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), expected_prerender_url));
  run_loop.Run();
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
      StreamingSearchPrefetchURLLoader::ResponseReader::
          ResponseDataReaderStatus::kCompleted,
      1);
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.Search.ResponseReuseCount",
      /*prerender_serving_times*/ 1, 1);
}

// Tests that prefetched response can be served to prerender client
// successfully.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       FetchPrerenderActivated) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(expected_prerender_url),
      {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});

  // 2. Prefetch and prerender should be triggered, and chrome is waiting for
  // the body.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  base::RunLoop run_loop;
  search_prefetch_service()->SetLoaderDestructionCallbackForTesting(
      GetCanonicalSearchURL(expected_prerender_url), run_loop.QuitClosure());
  NavigateToPrerenderedResult(expected_prerender_url);
  run_loop.Run();
  content::WaitForLoadStop(GetActiveWebContents());

  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
      StreamingSearchPrefetchURLLoader::ResponseReader::
          ResponseDataReaderStatus::kCompleted,
      1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPreload.ForwardingResult.WasServedToPrerender", 0);
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.Search.ResponseReuseCount", 1, 1);
}

// Tests that the SearchSuggestionService can trigger prerendering if it
// receives prerender hints after the previous prefetch request succeeds.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrerenderHintReceivedAfterCompletion) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Wait until prefetch request succeeds.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});
  std::string search_query_2 = "prer";
  ChangeAutocompleteResult(search_query_2, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint `expected_prefetch_url`, and
  // prerendering for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  // No prerender requests went through network, so there should be only one
  // request and it is with the prefetch flag attached.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

  // Activate.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();
  content::WaitForLoadStop(GetActiveWebContents());

  // No prerender requests went through network.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  histogram_tester.ExpectBucketCount(
      "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
      StreamingSearchPrefetchURLLoader::ResponseReader::
          ResponseDataReaderStatus::kCompleted,
      1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPreload.ForwardingResult.WasServedToPrerender", 0);
}

// Tests that once prefetch encountered error, prerender would be canceled as
// well.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrefetchErrorCancelsPrerender) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(SearchPreloadTestResponseDeferralType::kDeferBody);

  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Wait until prefetch request succeeds.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kCanBeServed});
  std::string search_query_2 = "prer";
  content::TestNavigationManager prerender_navigation_manager(
      GetActiveWebContents(), expected_prerender_url);
  ChangeAutocompleteResult(search_query_2, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint `expected_prefetch_url`, and
  // prerendering for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);

  // Ensure prerender has started to read response body.
  ASSERT_TRUE(prerender_navigation_manager.WaitForResponse());
  prerender_navigation_manager.ResumeNavigation();

  ShutDownSearchServer();
  prerender_observer.WaitForDestroyed();
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kRequestFailed});
  while (true) {
    int num_count = histogram_tester.GetBucketCount(
        "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
        StreamingSearchPrefetchURLLoader::ResponseReader::
            ResponseDataReaderStatus::kNetworkError);

    if (num_count) {
      EXPECT_EQ(num_count, 1);
      break;
    }
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }
}

// Tests that if prerender is canceled by itself before the loader receives
// response body from the internet, the correct result can be recorded.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrerenderDiscardedBeforeServingData) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(SearchPreloadTestResponseDeferralType::kDeferBody);

  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  content::TestNavigationManager prerender_navigation_manager(
      GetActiveWebContents(), expected_prerender_url);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // Wait until prefetch request succeeds.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kCanBeServed});
  // The suggestion service should hint `expected_prefetch_url`, and
  // prerendering for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  content::PrerenderHostId host_id =
      prerender_helper().GetHostForUrl(expected_prerender_url);

  // Ensure prerender has started to read response body.
  ASSERT_TRUE(prerender_navigation_manager.WaitForResponse());
  prerender_navigation_manager.ResumeNavigation();
  while (true) {
    if (prerender_navigation_manager.was_committed()) {
      break;
    }
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }

  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), host_id);
  prerender_helper().CancelPrerenderedPage(host_id);
  prerender_observer.WaitForDestroyed();
  prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  DispatchDelayedResponseTask();
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), expected_prerender_url));

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);

  // If the prerender is completely destroyed before the final state code
  // arrives, `kServingError` will be recorded, otherwise `kCompleted` will be
  // recorded. The timing issue is not controllable due to asynchronous Mojo
  // messages and asynchronous destruction tasks, so both state are expected.
  {
    while (true) {
      int num = histogram_tester.GetTotalSum(
          "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender");
      if (num >= 1) {
        break;
      }
      base::RunLoop run_loop;
      run_loop.RunUntilIdle();
    }
  }
  histogram_tester.ExpectTotalCount(
      "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender", 1);
  EXPECT_EQ(
      1,
      histogram_tester.GetBucketCount(
          "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
          StreamingSearchPrefetchURLLoader::ResponseReader::
              ResponseDataReaderStatus::kServingError) +
          histogram_tester.GetBucketCount(
              "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
              StreamingSearchPrefetchURLLoader::ResponseReader::
                  ResponseDataReaderStatus::kCompleted));
}

// Edge case: when the prerendering navigation is still reading from the cache,
// the loader would not be deleted until finishing reading.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       ServingToPrerenderingUntilCompletion) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferChunkedResponseBody);

  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");

  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // 1. Type the first query.
  std::string search_query = "prer";
  std::string prerender_query = "prerender";

  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  ChangeAutocompleteResult(search_query.substr(0, search_query.size() - 1),
                           prerender_query, PrerenderHint::kDisabled,
                           PrefetchHint::kEnabled);

  // 2. Trigger prefetch and serve the first part of response body.
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url),
                           {SearchPrefetchStatus::kCanBeServed});
  DispatchDelayedResponseTask();

  // 3. Trigger prerender.
  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  registry_observer.WaitForTrigger(expected_prerender_url);
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);

  // 4. Activate the prerendered page. Don't wait for completion of page load,
  // as it will not be completed until the remaining response is dispatched on
  // the step 6.
  NavigateToPrerenderedResult(
      expected_prerender_url,
      content::TestNavigationObserver::WaitEvent::kNavigationFinished);

  prerender_observer.WaitForActivation();

  // 5. After activation, the request would be deleted from the prefetched
  // request list.
  std::optional<SearchPrefetchStatus> status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  ASSERT_EQ(status, std::nullopt);

  // 6. And then we can dispatch the result.
  DispatchDelayedResponseTask();
  content::WaitForLoadStop(GetActiveWebContents());

  // Flush metrics.
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  histogram_tester.ExpectUniqueSample(
      "PageLoad.Internal.Prerender2.ActivatedPageLoaderStatus.Embedder_"
      "DefaultSearchEngine",
      std::abs(net::Error::OK), 1);
  // Prerender should not retry the request.
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
      StreamingSearchPrefetchURLLoader::ResponseReader::
          ResponseDataReaderStatus::kCompleted,
      1);
}

// It is possible that one prefetched response is served to multiple prerender
// in the current design.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       ServingToPrerenderNavigationTwice) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // 1. Type the first query.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(expected_prerender_url),
      {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});

  // 2. Prefetch and prerender should be triggered.
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  EXPECT_TRUE(prefetch_status.has_value());
  EXPECT_EQ(prefetch_status.value(), SearchPrefetchStatus::kComplete);

  // 3. Turns to another prediction.
  {
    content::PrerenderHostId host_id =
        prerender_helper().GetHostForUrl(expected_prerender_url);
    content::test::PrerenderHostObserver prerender_observer(
        *GetActiveWebContents(), host_id);
    ChangeAutocompleteResult("pref", "prefetch", PrerenderHint::kEnabled,
                             PrefetchHint::kEnabled);
    prerender_observer.WaitForDestroyed();
    prerender_helper().WaitForPrerenderLoadCompletion(
        *GetActiveWebContents(), GetSearchUrl("prefetch", UrlType::kPrerender));
  }
  // 4. The previous prefetch response should still exist.
  prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prerender_url));
  ASSERT_EQ(SearchPrefetchStatus::kComplete, prefetch_status.value());

  // 5. Prerender the page again.
  {
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetActiveWebContents());
    ChangeAutocompleteResult(search_query_1, prerender_query,
                             PrerenderHint::kEnabled, PrefetchHint::kEnabled);
    registry_observer.WaitForTrigger(expected_prerender_url);
  }
  {
    prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                      expected_prerender_url);
    content::test::PrerenderHostObserver prerender_observer(
        *GetActiveWebContents(), expected_prerender_url);
    base::RunLoop run_loop;
    search_prefetch_service()->SetLoaderDestructionCallbackForTesting(
        GetCanonicalSearchURL(expected_prerender_url), run_loop.QuitClosure());
    NavigateToPrerenderedResult(expected_prerender_url);
    prerender_observer.WaitForActivation();
    search_prefetch_service()->FireAllExpiryTimerForTesting();
    run_loop.Run();
  }

  // This one was recorded by the loader fetching the "prerender" search term.
  histogram_tester.ExpectBucketCount(
      "Prerender.Experimental.Search.ResponseReuseCount",
      /*prerender_serving_times*/ 2, 1);
  // This one was recorded by the loader fetching the "prefetch" search term.
  histogram_tester.ExpectBucketCount(
      "Prerender.Experimental.Search.ResponseReuseCount",
      /*prerender_serving_times*/ 1, 1);
}

// Fake URLLoader that reads the prefetched response from memory cache.
class SearchPreloadServingTestURLLoader
    : public network::mojom::URLLoaderClient,
      public mojo::DataPipeDrainer::Client {
 public:
  SearchPreloadServingTestURLLoader() = default;
  ~SearchPreloadServingTestURLLoader() override = default;

  SearchPreloadServingTestURLLoader(const SearchPreloadServingTestURLLoader&) =
      delete;
  SearchPreloadServingTestURLLoader& operator=(
      const SearchPreloadServingTestURLLoader&) = delete;

  mojo::PendingReceiver<network::mojom::URLLoader>
  BindURLloaderAndGetReceiver() {
    return remote_.BindNewPipeAndPassReceiver();
  }
  mojo::PendingRemote<network::mojom::URLLoaderClient>
  BindURLLoaderClientAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }
  void DisconnectMojoPipes() {
    remote_.reset();
    receiver_.reset();
  }

 private:
  // network::mojom::URLLoaderClient
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
    NOTREACHED();
  }
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    pipe_drainer_ =
        std::make_unique<mojo::DataPipeDrainer>(this, std::move(body));
  }
  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    NOTREACHED();
  }
  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback callback) override {
    NOTREACHED();
  }
  void OnTransferSizeUpdated(int32_t transfer_size_diff) override { return; }
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    return;
  }

  // mojo::DataPipeDrainer::Client
  void OnDataAvailable(base::span<const uint8_t> data) override { return; }
  void OnDataComplete() override { return; }

  mojo::Remote<network::mojom::URLLoader> remote_;
  mojo::Receiver<network::mojom::URLLoaderClient> receiver_{this};
  std::unique_ptr<mojo::DataPipeDrainer> pipe_drainer_;
};

// Regression test for https://crbug.com/40936560.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PrerenderHandlerExecutedAfterPrefetchHandler) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // 1. Type the query to start  prefetch.
  std::string search_query_1 = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);
  ChangeAutocompleteResult(search_query_1, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url),
                           {SearchPrefetchStatus::kComplete});

  // 2. Prepare network requests and handlers.
  network::ResourceRequest prerender_serving_request =
      CreateServingRequest(expected_prerender_url);
  network::ResourceRequest prefetch_serving_request =
      CreateServingRequest(expected_prerender_url);

  SearchPrefetchURLLoader::RequestHandler prerender_serving_handler =
      CreatePrerenderRequestHandler(prerender_serving_request);
  if (!prerender_serving_handler) {
    NOTREACHED() << "prerender handler should not be an empty callback!";
  }
  SearchPrefetchURLLoader::RequestHandler prefetch_serving_handler =
      CreatePrefetchRequestHandler(prefetch_serving_request);
  if (!prefetch_serving_handler) {
    NOTREACHED() << "prefetch handler should not be an empty callback!";
  }
  SearchPreloadServingTestURLLoader prefetch_serving_loader;
  SearchPreloadServingTestURLLoader prerender_serving_loader;

  // 3. Execute prefetch handler callback first, this should take the prefetched
  // result away.
  std::move(prefetch_serving_handler)
      .Run(prerender_serving_request,
           prefetch_serving_loader.BindURLloaderAndGetReceiver(),
           prefetch_serving_loader.BindURLLoaderClientAndGetRemote());

  // 4. Then executed the prerender one. The test should not crash.
  std::move(prerender_serving_handler)
      .Run(prerender_serving_request,
           prerender_serving_loader.BindURLloaderAndGetReceiver(),
           prerender_serving_loader.BindURLLoaderClientAndGetRemote());

  prefetch_serving_loader.DisconnectMojoPipes();
  prerender_serving_loader.DisconnectMojoPipes();
}

// We cannot open the result in another tab on Android.
#if !BUILDFLAG(IS_ANDROID)

// Tests that even when prerendering is not failed, users can open the
// prefetched result in another tab and activate the prefetched response
// successfully.
#if (BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)) && \
    defined(ADDRESS_SANITIZER)
#define MAYBE_OpenPrefetchedResponseInBackgroundedTab \
  DISABLED_OpenPrefetchedResponseInBackgroundedTab
#else
#define MAYBE_OpenPrefetchedResponseInBackgroundedTab \
  OpenPrefetchedResponseInBackgroundedTab
#endif
// TODO(crbug.com/40272425): Flaky on chromiumos ASAN LSAN and Linux
// ASAN.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       MAYBE_OpenPrefetchedResponseInBackgroundedTab) {
  base::HistogramTester histogram_tester;
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferChunkedResponseBody);

  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kNavigatedUrl = embedded_test_server()->GetURL("/title1.html");

  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // 1. Type the first query.
  std::string search_query = "prer";
  std::string prerender_query = "prerender";

  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  ChangeAutocompleteResult(search_query.substr(0, search_query.size() - 1),
                           prerender_query, PrerenderHint::kDisabled,
                           PrefetchHint::kEnabled);

  // 2. Trigger prefetch and serve the first part of response body.
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url),
                           {SearchPrefetchStatus::kCanBeServed});
  DispatchDelayedResponseTask();

  {
    // 3. Trigger prerender.
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetActiveWebContents());
    ChangeAutocompleteResult(search_query, prerender_query,
                             PrerenderHint::kEnabled, PrefetchHint::kEnabled);
    registry_observer.WaitForTrigger(expected_prerender_url);

    // This ensures that the request handler from
    // SearchPrefetchURLLoaderInterceptor fully process the request.
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);

  // 4. Open the search in a background new tab. This is the default disposition
  // when users open a suggestion in another tab. Prerender will be canceled in
  // this case.
  content::WebContents* new_prefetch_tab = GetActiveWebContents()->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          expected_prerender_url,
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)),
      /*navigation_handle_callback=*/{});
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prerender_url), {});

  // TODO(crbug.com/40259971): Ideally we should open the tab with the
  // prerendered result.
  prerender_observer.WaitForDestroyed();

  // 5. And then we can dispatch the result. We no longer need to delay
  // responses.
  DispatchDelayedResponseTask();
  content::WaitForLoadStop(new_prefetch_tab);
  set_service_deferral_type(SearchPreloadTestResponseDeferralType::kNoDeferral);

  // 6. The popup autocomplete window in the current tab is still open, type
  // something more to trigger prerender again. Note the old prerender was
  // canceled at step 4.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  {
    content::test::PrerenderHostRegistryObserver new_registry_observer(
        *GetActiveWebContents());
    ChangeAutocompleteResult(search_query + "e", prerender_query,
                             PrerenderHint::kEnabled, PrefetchHint::kEnabled);
    new_registry_observer.WaitForTrigger(expected_prerender_url);
  }

  // 7.  Navigate to the prerendered page in the same tab.
  NavigateToPrerenderedResult(expected_prerender_url);
  content::WaitForLoadStop(GetActiveWebContents());


  // Both of them loaded full content.
  std::string inner_html = content::EvalJs(GetActiveWebContents(),
                                           "document.documentElement.innerHTML")
                               .ExtractString();
  EXPECT_TRUE(inner_html.contains("PREFETCH"));
  std::string prefetch_inner_html =
      content::EvalJs(new_prefetch_tab, "document.documentElement.innerHTML")
          .ExtractString();
  EXPECT_TRUE(prefetch_inner_html.contains("PREFETCH"));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));
  EXPECT_EQ(2, prerender_helper().GetRequestCount(expected_prefetch_url));

  // For the second response, `kCompleted` should be recorded. For the first
  // one, if the prerender is completely destroyed before the final state code
  // arrives, `kServingError` will be recorded, otherwise `kCompleted` will be
  // recorded. The timing issue is not controllable due to asynchronous Mojo
  // messages and asynchronous destruction tasks, so both state are expected.
  EXPECT_EQ(
      2,
      histogram_tester.GetBucketCount(
          "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
          StreamingSearchPrefetchURLLoader::ResponseReader::
              ResponseDataReaderStatus::kServingError) +
          histogram_tester.GetBucketCount(
              "Omnibox.SearchPreload.ResponseDataReaderFinalStatus.Prerender",
              StreamingSearchPrefetchURLLoader::ResponseReader::
                  ResponseDataReaderStatus::kCompleted));
  CheckCorrectForwardingResultMetric(
      histogram_tester,
      StreamingSearchPrefetchURLLoader::ForwardingResult::kCompleted, 1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

class SearchPrefetchThrottleBrowserTest
    : public SearchPreloadUnifiedBrowserTest {
 public:
  SearchPrefetchThrottleBrowserTest() = default;

 protected:
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kEnabledWithNoTrigger};
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchThrottleBrowserTest,
                       ThrottleSearchPrefetchRequest) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  GURL prewarm_url = GetSearchUrl("prewarm", UrlType::kReal);
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Defer headers so prewarm hangs.
  set_service_deferral_type(
      SearchPreloadTestResponseDeferralType::kDeferHeader);

  // Start Prewarm.
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  auto* service = SearchPreloadProgressServiceFactory::GetForProfile(
      Profile::FromBrowserContext(GetActiveWebContents()->GetBrowserContext()));
  EXPECT_TRUE(service && service->HasOnGoingSearchPrewarm());

  // Trigger Prefetch.
  std::string search_query = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);

  // Create prediction/prefetch attempt.
  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Verify Prefetch is NOT started (throttled).
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prefetch_url));

  // Ensure Prewarm is still ongoing.
  EXPECT_TRUE(service && service->HasOnGoingSearchPrewarm());

  // Release Prewarm Headers.
  DispatchDelayedResponseTask();

  // Now Prewarm headers received.
  // PrerenderManager should notify callback.
  // SearchPrefetchRequest should resume.

  // We need to wait for the prefetch request to arrive at the server.
  // Since we also defer headers for prefetch (same handler), it will arrive and
  // hang.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return prerender_helper().GetRequestCount(expected_prefetch_url) > 0;
  }));

  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
}

class SearchPrefetchActivationBeaconBrowserTest
    : public SearchPreloadUnifiedBrowserTest {
 public:
  SearchPrefetchActivationBeaconBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kPrefetchActivationBeacon);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchPrefetchActivationBeaconBrowserTest,
                       ActivationBeaconSent) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // Trigger Prefetch.
  std::string search_query = "beacon_test";
  std::string prerender_query = "beacon_test";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Wait for prefetch to complete.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  // Navigate to the prefetched result.
  NavigateToPrerenderedResult(expected_prefetch_url);

  // Wait for the beacon request to be received by the server.
  WaitForActivationBeacon();
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchActivationBeaconBrowserTest,
                       SearchPrefetchToPrerenderUpgradeActivationBeaconSent) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  // Trigger Prefetch and Prerender.
  std::string search_query = "beacon_test";
  std::string prerender_query = "beacon_test";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint expected_prerender_url, and prerendering
  // for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  // Prefetch should be triggered as well.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  // No prerender requests went through network, so there should be only one
  // request and it is with the prefetch flag attached.
  EXPECT_EQ(1, prerender_helper().GetRequestCount(expected_prefetch_url));
  EXPECT_EQ(0, prerender_helper().GetRequestCount(expected_prerender_url));

  // The activation beacon should NOT be sent during prerendering.
  EXPECT_FALSE(beacon_received());

  // Navigate to the prerendered result.
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();

  // Wait for the beacon request to be received by the server.
  WaitForActivationBeacon();
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchActivationBeaconBrowserTest,
                       ActivationBeaconSendsFilteredCookies) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "beacon_test";
  std::string prerender_query = "beacon_test";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);

  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=1"));
  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "deleted_cookie=1"));

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=updated"));
  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url,
                                 "deleted_cookie=; Max-Age=0"));
  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t1_cookie=2"));

  NavigateToPrerenderedResult(expected_prefetch_url);
  WaitForActivationBeacon();
  EXPECT_EQ(beacon_cookie_header(), "t0_cookie=updated");
}

// TODO(crbug.com/393195683): Same as the FetchPrerenderActivated test, the
// user agent mismatch will cause the test to fail on Android desktop.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
#define MAYBE_SearchPrefetchToPrerenderUpgradeActivationBeaconSendsFilteredCookies \
  DISABLED_SearchPrefetchToPrerenderUpgradeActivationBeaconSendsFilteredCookies
#else
#define MAYBE_SearchPrefetchToPrerenderUpgradeActivationBeaconSendsFilteredCookies \
  SearchPrefetchToPrerenderUpgradeActivationBeaconSendsFilteredCookies
#endif
IN_PROC_BROWSER_TEST_F(
    SearchPrefetchActivationBeaconBrowserTest,
    MAYBE_SearchPrefetchToPrerenderUpgradeActivationBeaconSendsFilteredCookies) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "beacon_test";
  std::string prerender_query = "beacon_test";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=1"));
  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "deleted_cookie=1"));

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=updated"));
  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url,
                                 "deleted_cookie=; Max-Age=0"));

  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  NavigateToPrerenderedResult(expected_prerender_url);
  prerender_observer.WaitForActivation();

  WaitForActivationBeacon();
  EXPECT_EQ(beacon_cookie_header(), "t0_cookie=updated");
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchActivationBeaconBrowserTest,
                       ActivationBeaconOmitsCookiesWhenCookiesBlocked) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "beacon_test";
  std::string prerender_query = "beacon_test";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);

  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=1"));

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  // Block cookies for `expected_prefetch_url` after prefetch completes and
  // before activation.
  HostContentSettingsMapFactory::GetForProfile(GetProfile())
      ->SetContentSettingDefaultScope(
          expected_prefetch_url, expected_prefetch_url,
          ContentSettingsType::COOKIES, CONTENT_SETTING_BLOCK);

  NavigateToPrerenderedResult(expected_prefetch_url);
  WaitForActivationBeacon();
  EXPECT_EQ(beacon_cookie_header(), std::nullopt);
}

IN_PROC_BROWSER_TEST_F(SearchPrefetchActivationBeaconBrowserTest,
                       ActivationBeaconRetainsCookiesWhenSessionOnly) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "beacon_test";
  std::string prerender_query = "beacon_test";
  GURL expected_prefetch_url =
      GetSearchUrl(prerender_query, UrlType::kPrefetch);

  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=1"));

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);
  WaitUntilStatusChangesTo(GetCanonicalSearchURL(expected_prefetch_url),
                           {SearchPrefetchStatus::kComplete});

  HostContentSettingsMapFactory::GetForProfile(GetProfile())
      ->SetContentSettingDefaultScope(
          expected_prefetch_url, expected_prefetch_url,
          ContentSettingsType::COOKIES, CONTENT_SETTING_SESSION_ONLY);
  ASSERT_TRUE(content::SetCookie(GetActiveWebContents()->GetBrowserContext(),
                                 expected_prefetch_url, "t0_cookie=updated"));

  NavigateToPrerenderedResult(expected_prefetch_url);
  WaitForActivationBeacon();
  EXPECT_EQ(beacon_cookie_header(), "t0_cookie=updated");
}

// Tests that the prerendering initial navigation has the correct
// NavigationHandleUserData initiator location attached.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       PreloadingNavigationHandleUserData) {
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  std::string search_query = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  page_load_metrics::TestNavigationObserver omnibox_observer(
      GetActiveWebContents());

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint expected_prerender_url, and prerendering
  // for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  ASSERT_TRUE(omnibox_observer.navigation_initiator().has_value());
  EXPECT_EQ(omnibox_observer.navigation_initiator().value(),
            chrome_navigation_initiator::kOmniboxDefaultSearchEngine);
}

// TODO(crbug.com/517725655): Flaky on Android due to the wait mechanism,
// investigate and re-enable this test.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_SearchPrefetchServedNavigationHandleUserData \
  DISABLED_SearchPrefetchServedNavigationHandleUserData
#else
#define MAYBE_SearchPrefetchServedNavigationHandleUserData \
  SearchPrefetchServedNavigationHandleUserData
#endif
// Tests that a navigation served by search prefetch marks
// NavigationHandleUserData and records PreloadServingMetrics.
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       MAYBE_SearchPrefetchServedNavigationHandleUserData) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "pre";
  std::string prefetch_query = "prefetch";
  GURL expected_prefetch_url = GetSearchUrl(prefetch_query, UrlType::kPrefetch);
  GURL expected_real_url = GetSearchUrl(prefetch_query, UrlType::kReal);

  ChangeAutocompleteResult(search_query, prefetch_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Wait until prefetch request succeeds.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(expected_prefetch_url),
      {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});

  page_load_metrics::TestNavigationObserver omnibox_observer(
      GetActiveWebContents());

  page_load_metrics::PageLoadMetricsTestWaiter waiter(GetActiveWebContents());
  waiter.AddPageExpectation(page_load_metrics::PageLoadMetricsTestWaiter::
                                TimingField::kFirstContentfulPaint);

  base::RepeatingCallback<void(content::NavigationHandle&)>
      navigation_handle_callback =
          page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
              chrome_navigation_initiator::kOmniboxDefaultSearchEngine);

  GetActiveWebContents()->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          expected_real_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)),
      std::move(navigation_handle_callback));
  waiter.Wait();

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  ASSERT_TRUE(omnibox_observer.navigation_initiator().has_value());
  EXPECT_EQ(omnibox_observer.navigation_initiator().value(),
            chrome_navigation_initiator::kOmniboxDefaultSearchEngine);
  EXPECT_TRUE(omnibox_observer.is_served_by_legacy_search_prefetch());

  // Navigate away to flush PreloadServingMetrics.
  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("about:blank")));

  histogram_tester.ExpectUniqueSample(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByOmniboxDefaultSearchEngine.ToAll",
      1 /* kPrefetch */, 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadNone",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrefetch",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrerender",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadNone",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadPrefetch",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadPrerender",
      0);
}

class SearchPreloadUnifiedMetricsDisabledBrowserTest
    : public SearchPreloadUnifiedBrowserTest {
 public:
  SearchPreloadUnifiedMetricsDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(kSearchPrefetchPreloadServingMetrics);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// TODO(crbug.com/517725655): Flaky on Android due to the wait mechanism,
// investigate and re-enable this test.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_SearchPrefetchServedNavigationHandleUserDataFeatureDisabled \
  DISABLED_SearchPrefetchServedNavigationHandleUserDataFeatureDisabled
#else
#define MAYBE_SearchPrefetchServedNavigationHandleUserDataFeatureDisabled \
  SearchPrefetchServedNavigationHandleUserDataFeatureDisabled
#endif
// Tests that a navigation served by search prefetch does not mark
// NavigationHandleUserData or record PreloadServingMetrics as kPrefetch
// when kSearchPrefetchPreloadServingMetrics is disabled.
IN_PROC_BROWSER_TEST_F(
    SearchPreloadUnifiedMetricsDisabledBrowserTest,
    MAYBE_SearchPrefetchServedNavigationHandleUserDataFeatureDisabled) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();

  std::string search_query = "pre";
  std::string prefetch_query = "prefetch";
  GURL expected_prefetch_url = GetSearchUrl(prefetch_query, UrlType::kPrefetch);
  GURL expected_real_url = GetSearchUrl(prefetch_query, UrlType::kReal);

  ChangeAutocompleteResult(search_query, prefetch_query,
                           PrerenderHint::kDisabled, PrefetchHint::kEnabled);

  // Wait until prefetch request succeeds.
  std::optional<SearchPrefetchStatus> prefetch_status =
      search_prefetch_service()->GetSearchPrefetchStatusForTesting(
          GetCanonicalSearchURL(expected_prefetch_url));
  EXPECT_TRUE(prefetch_status.has_value());
  WaitUntilStatusChangesTo(
      GetCanonicalSearchURL(expected_prefetch_url),
      {SearchPrefetchStatus::kCanBeServed, SearchPrefetchStatus::kComplete});

  page_load_metrics::TestNavigationObserver omnibox_observer(
      GetActiveWebContents());

  page_load_metrics::PageLoadMetricsTestWaiter waiter(GetActiveWebContents());
  waiter.AddPageExpectation(page_load_metrics::PageLoadMetricsTestWaiter::
                                TimingField::kFirstContentfulPaint);

  base::RepeatingCallback<void(content::NavigationHandle&)>
      navigation_handle_callback =
          page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
              chrome_navigation_initiator::kOmniboxDefaultSearchEngine);

  GetActiveWebContents()->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          expected_real_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)),
      std::move(navigation_handle_callback));
  waiter.Wait();

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  ASSERT_TRUE(omnibox_observer.navigation_initiator().has_value());
  EXPECT_EQ(omnibox_observer.navigation_initiator().value(),
            chrome_navigation_initiator::kOmniboxDefaultSearchEngine);
  EXPECT_FALSE(omnibox_observer.is_served_by_legacy_search_prefetch());

  // Navigate away to flush PreloadServingMetrics.
  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("about:blank")));

  histogram_tester.ExpectUniqueSample(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByOmniboxDefaultSearchEngine.ToAll",
      0 /* kNoInstantLoad */, 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadNone",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrefetch",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrerender",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadNone",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadPrefetch",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadPrerender",
      0);
}

// TODO(crbug.com/393195683): User-agent override mismatch causes this test to
// fail on Android desktop.
// TODO(crbug.com/517725655): Flaky on Android due to the wait mechanism.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_SearchPrerenderServedNavigationHandleUserData \
  DISABLED_SearchPrerenderServedNavigationHandleUserData
#else
#define MAYBE_SearchPrerenderServedNavigationHandleUserData \
  SearchPrerenderServedNavigationHandleUserData
#endif
// Tests that a navigation served by search prerender marks
// NavigationHandleUserData and records PreloadServingMetrics.
// When both prefetch and prerender are triggered and served (the prefetch
// serves the prerender navigation, and the prerender is activated for the
// primary navigation), PreloadServingMetrics prioritizes prerender over
// prefetch and records a single UsedInstantLoad sample (kPrerender).
IN_PROC_BROWSER_TEST_F(SearchPreloadUnifiedBrowserTest,
                       MAYBE_SearchPrerenderServedNavigationHandleUserData) {
  base::HistogramTester histogram_tester;
  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), kInitialUrl));
  SetUpContext();
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  std::string search_query = "pre";
  std::string prerender_query = "prerender";
  GURL expected_prerender_url =
      GetSearchUrl(prerender_query, UrlType::kPrerender);

  page_load_metrics::TestNavigationObserver omnibox_observer(
      GetActiveWebContents());

  ChangeAutocompleteResult(search_query, prerender_query,
                           PrerenderHint::kEnabled, PrefetchHint::kEnabled);

  // The suggestion service should hint expected_prerender_url, and prerendering
  // for this url should start.
  registry_observer.WaitForTrigger(expected_prerender_url);
  prerender_helper().WaitForPrerenderLoadCompletion(*GetActiveWebContents(),
                                                    expected_prerender_url);

  ASSERT_TRUE(omnibox_observer.navigation_initiator().has_value());
  EXPECT_EQ(omnibox_observer.navigation_initiator().value(),
            chrome_navigation_initiator::kOmniboxDefaultSearchEngine);
  EXPECT_TRUE(omnibox_observer.is_served_by_legacy_search_prefetch());

  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), expected_prerender_url);
  page_load_metrics::PageLoadMetricsTestWaiter waiter(GetActiveWebContents());
  waiter.AddPageExpectation(page_load_metrics::PageLoadMetricsTestWaiter::
                                TimingField::kFirstContentfulPaint);

  base::RepeatingCallback<void(content::NavigationHandle&)>
      navigation_handle_callback =
          page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
              chrome_navigation_initiator::kOmniboxDefaultSearchEngine);

  GetActiveWebContents()->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          expected_prerender_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)),
      std::move(navigation_handle_callback));
  prerender_observer.WaitForActivation();
  waiter.Wait();

  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchPrefetch.PrefetchFinalStatus.SuggestionPrefetch",
      SearchPrefetchStatus::kPrefetchServedForRealNavigation, 1);

  // Navigate away to flush PreloadServingMetrics.
  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("about:blank")));

  // Even though both prefetch and prerender were served, PreloadServingMetrics
  // only records one UsedInstantLoad bucket per navigation in order of priority
  // (BFCache -> Prerender -> Prefetch -> NoInstantLoad), so it records
  // kPrerender here.
  histogram_tester.ExpectUniqueSample(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByOmniboxDefaultSearchEngine.ToAll",
      2 /* kPrerender */, 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll.InstantLoadNone",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrefetch",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByAll.ToAll."
      "InstantLoadPrerender",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadNone",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadPrefetch",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.PageLoad.Clients.PaintTiming."
      "NavigationToFirstContentfulPaint.InitiatedByOmniboxDefaultSearchEngine."
      "ToAll.InstantLoadPrerender",
      1);
}

}  // namespace
