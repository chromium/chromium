// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/navigation_predictor/search_engine_preconnector.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/time.h"
#include "chrome/browser/battery/battery_saver.h"
#include "chrome/browser/navigation_predictor/navigation_predictor_keyed_service.h"
#include "chrome/browser/navigation_predictor/navigation_predictor_keyed_service_factory.h"
#include "chrome/browser/navigation_predictor/search_engine_dictionary_prewarmer.h"
#include "chrome/browser/navigation_predictor/search_engine_preconnector_keyed_service_factory.h"
#include "chrome/browser/predictors/loading_predictor.h"
#include "chrome/browser/predictors/loading_predictor_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/subresource_filter/subresource_filter_browser_test_harness.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/preconnect_manager.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/features.h"
#include "net/base/reconnect_notifier.h"
#include "net/base/request_priority.h"
#include "net/dns/mock_host_resolver.h"
#include "net/net_buildflags.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/test/test_network_context.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "chrome/browser/navigation_predictor/navigation_predictor_features.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "services/network/test/mock_device_bound_session_manager.h"
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

namespace {

class SearchEnginePreconnectorBrowserTest
    : public subresource_filter::SubresourceFilterBrowserTest,
      public content::PreconnectManager::Observer {
 public:
  static constexpr char kFakeSearch[] = "https://www.fakesearch.com/";
  static constexpr char kGoogleSearch[] = "https://www.google.com/";

  SearchEnginePreconnectorBrowserTest() = default;
  ~SearchEnginePreconnectorBrowserTest() override = default;

  void SetUp() override {
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->ServeFilesFromSourceDirectory(
        "chrome/test/data/navigation_predictor");
    ASSERT_TRUE(https_server_->Start());

    preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()] = 0;
    preresolve_counts_[GURL(kGoogleSearch)] = 0;
    preresolve_counts_[GURL(kFakeSearch)] = 0;

    subresource_filter::SubresourceFilterBrowserTest::SetUp();
  }

  SearchEnginePreconnector* GetSearchEnginePreconnector() {
    if (PreconnectFromKeyedServiceEnabled()) {
      return SearchEnginePreconnectorKeyedServiceFactory::GetForProfile(
          browser()->GetProfile());
    }

    NavigationPredictorKeyedService* navigation_predictor_keyed_service =
        NavigationPredictorKeyedServiceFactory::GetForProfile(
            browser()->GetProfile());
    EXPECT_TRUE(navigation_predictor_keyed_service);

    return navigation_predictor_keyed_service->search_engine_preconnector();
  }

  void SetUpOnMainThread() override {
    subresource_filter::SubresourceFilterBrowserTest::SetUpOnMainThread();
    host_resolver()->ClearRules();

    // Get notified for Loading predictor's preconnect observer.
    auto* loading_predictor =
        predictors::LoadingPredictorFactory::GetForProfile(
            browser()->GetProfile());
    ASSERT_TRUE(loading_predictor);
    loading_predictor->preconnect_manager()->SetObserverForTesting(this);

    // Also get notified for the SearchEnginePreconnect's preconnect observer
    SearchEnginePreconnector* preconnector = GetSearchEnginePreconnector();
    ASSERT_TRUE(preconnector);
    preconnector->GetPreconnectManager().SetObserverForTesting(this);

    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(model);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);
    ASSERT_TRUE(model->loaded());
  }

  const GURL GetTestURL(const char* file) const {
    return https_server_->GetURL(file);
  }

  void OnPreconnectUrl(
      const GURL& url,
      int num_sockets,
      bool allow_credentials,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      mojo::PendingRemote<network::mojom::ConnectionChangeObserverClient>&
          observer) override {
    const GURL origin = url.DeprecatedGetOriginAsURL();
    if (!preresolve_counts_.contains(origin)) {
      return;
    }

    // Take the observer so that we can manually send mojo message.
    if (observer.is_valid()) {
      remote_.reset();
      remote_.Bind(std::move(observer));
    }

    ++preresolve_counts_[origin];
    if (run_loops_[origin]) {
      run_loops_[origin]->Quit();
    }
  }

  void OnPreresolveFinished(
      const GURL& url,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      mojo::PendingRemote<network::mojom::ConnectionChangeObserverClient>&
          observer,
      bool success) override {
    const GURL origin = url.DeprecatedGetOriginAsURL();
    if (!preresolve_counts_.contains(origin)) {
      return;
    }

    // In legacy pipeline, for unresolvable test hosts (e.g. www.google.com with
    // cleared DNS rules), PreconnectUrl is skipped, so we record completion
    // here and bind the observer remote so tests can simulate connection
    // changes.
    if (!success) {
      if (observer.is_valid()) {
        remote_.reset();
        remote_.Bind(std::move(observer));
      }
      ++preresolve_counts_[origin];
      if (run_loops_[origin]) {
        run_loops_[origin]->Quit();
      }
    }
  }

  void WaitForPreresolveCountForURL(const GURL& url, int expected_count) {
    const GURL origin = url.DeprecatedGetOriginAsURL();
    EXPECT_TRUE(preresolve_counts_.contains(origin));
    while (preresolve_counts_[origin] < expected_count) {
      run_loops_[origin] = std::make_unique<base::RunLoop>();
      run_loops_[origin]->Run();
      run_loops_[origin].reset();
    }
  }

  void WaitForDelay(base::TimeDelta delay) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), delay);
    run_loop.Run();
  }

  virtual bool PreconnectFromKeyedServiceEnabled() const;

 protected:
  std::map<GURL, int> preresolve_counts_;
  base::test::ScopedFeatureList feature_list_;
  std::map<GURL, std::unique_ptr<base::RunLoop>> run_loops_;

  mojo::Remote<network::mojom::ConnectionChangeObserverClient> remote_;

 private:
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
};

bool SearchEnginePreconnectorBrowserTest::PreconnectFromKeyedServiceEnabled()
    const {
  return SearchEnginePreconnector::ShouldBeEnabledAsKeyedService();
}

// static
constexpr char SearchEnginePreconnectorBrowserTest::kFakeSearch[];
constexpr char SearchEnginePreconnectorBrowserTest::kGoogleSearch[];

class SearchEnginePreconnectorNoDelaysBrowserTest
    : public SearchEnginePreconnectorBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SearchEnginePreconnectorNoDelaysBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}}};

    std::vector<base::test::FeatureRef> disabled_features;

    if (PreconnectFromKeyedServiceEnabled()) {
      enabled_features.push_back(
          {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
    } else {
      disabled_features.emplace_back(features::kPreconnectFromKeyedService);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  bool PreconnectFromKeyedServiceEnabled() const override { return GetParam(); }

  ~SearchEnginePreconnectorNoDelaysBrowserTest() override = default;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SearchEnginePreconnectorNoDelaysBrowserTest,
                         ::testing::Bool());

// Test routinely flakes on the Mac10.11 Tests bot (https://crbug.com/40726926).
IN_PROC_BROWSER_TEST_P(SearchEnginePreconnectorNoDelaysBrowserTest,
                       DISABLED_PreconnectSearch) {
  // Put the fake search URL to be preconnected in foreground.
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);
  // Verifies that the default search is preconnected.
  constexpr char16_t kShortName[] = u"test";
  constexpr char kSearchURL[] = "/anchors_different_area.html?q={searchTerms}";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  // Check default URL is being preconnected and test URL is not.
  const GURL kDefaultUrl(kGoogleSearch);
  WaitForPreresolveCountForURL(kDefaultUrl, 1);
  EXPECT_EQ(1, preresolve_counts_[kDefaultUrl]);
  EXPECT_EQ(0, preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()]);

  TemplateURLData data;
  data.SetShortName(kShortName);
  data.SetKeyword(data.short_name());
  data.SetURL(GetTestURL(kSearchURL).spec());
  data.preconnect_to_search_url = true;

  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  // Put the fake search URL to be preconnected in foreground.
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  // After switching search providers, the test URL should now start being
  // preconnected.
  WaitForPreresolveCountForURL(GetTestURL("/"), 1);
  // Preconnect should occur for DSE.
  EXPECT_EQ(1, preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()]);
}

// TODO(crbug.com/413293448): Flaky test
IN_PROC_BROWSER_TEST_P(SearchEnginePreconnectorNoDelaysBrowserTest,
                       DISABLED_PreconnectOnlyInForeground) {
  constexpr char16_t kShortName[] = u"test";
  constexpr char kSearchURL[] = "/anchors_different_area.html?q={searchTerms}";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data;
  data.SetShortName(kShortName);
  data.SetKeyword(data.short_name());
  data.SetURL(GetTestURL(kSearchURL).spec());
  data.preconnect_to_search_url = true;

  // Set the DSE to the test URL.
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  // Ensure that we wait long enough to trigger preconnects.
  WaitForDelay(base::Milliseconds(200));

  TemplateURLData data_fake_search;
  data_fake_search.SetShortName(kShortName);
  data_fake_search.SetKeyword(data.short_name());
  data_fake_search.SetURL(kFakeSearch);
  data_fake_search.preconnect_to_search_url = true;

  template_url = model->Add(std::make_unique<TemplateURL>(data_fake_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  // The keyed service may already have preconnected to the previous DSE.
  preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()] = 0;

  // Put the fake search URL to be preconnected in foreground.
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);
  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Preconnect should occur for fake search.
  EXPECT_EQ(1, preresolve_counts_[search_url]);

  // No preconnects should have been issued for the test URL.
  EXPECT_EQ(0, preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()]);
}

class SearchEnginePreconnectorForegroundBrowserTest
    : public SearchEnginePreconnectorBrowserTest,
      public testing::WithParamInterface<std::tuple<bool, bool, bool>> {
 public:
  SearchEnginePreconnectorForegroundBrowserTest() {
    {
      std::vector<base::test::FeatureRefAndParams> enabled_features;
      std::vector<base::test::FeatureRef> disabled_features;
      if (skip_in_background()) {
        enabled_features.push_back({features::kPreconnectToSearch,
                                    {{"startup_delay_ms", "1000000"},
                                     {"skip_in_background", "true"}}});
      } else {
        enabled_features.push_back({features::kPreconnectToSearch,
                                    {{"startup_delay_ms", "1000000"},
                                     {"skip_in_background", "false"}}});
      }

      if (PreconnectFromKeyedServiceEnabled()) {
        enabled_features.push_back(
            {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
      } else {
        disabled_features.emplace_back(features::kPreconnectFromKeyedService);
      }

      feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                  disabled_features);
    }
  }

  bool skip_in_background() const { return std::get<0>(GetParam()); }

  bool load_page() const { return std::get<1>(GetParam()); }

  bool PreconnectFromKeyedServiceEnabled() const override {
    return std::get<2>(GetParam());
  }

  ~SearchEnginePreconnectorForegroundBrowserTest() override = default;

  base::SimpleTestTickClock tick_clock_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SearchEnginePreconnectorForegroundBrowserTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool(),
                                            ::testing::Bool()));

// Test that search engine preconnects are done only if the browser app is
// likely in foreground.
//
// TODO(crbug.com/413293448): Disabled the test for flakiness due to test setup.
IN_PROC_BROWSER_TEST_P(SearchEnginePreconnectorForegroundBrowserTest,
                       DISABLED_PreconnectOnlyInForeground) {
  static const char16_t kShortName[] = u"test";
  static const char kSearchURL[] =
      "/anchors_different_area.html?q={searchTerms}";
  static const char kSearchURLWithQuery[] =
      "/anchors_different_area.html?q=porgs";

  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data;
  data.SetShortName(kShortName);
  data.SetKeyword(data.short_name());
  data.SetURL(GetTestURL(kSearchURL).spec());
  data.preconnect_to_search_url = true;

  // Set the DSE to the test URL.
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  // Ensure that we wait long enough to trigger preconnects.
  WaitForDelay(base::Milliseconds(200));

  TemplateURLData data_fake_search;
  data_fake_search.SetShortName(kShortName);
  data_fake_search.SetKeyword(data.short_name());
  const GURL fake_search_url(kFakeSearch);
  data_fake_search.SetURL(kFakeSearch);
  data_fake_search.preconnect_to_search_url = true;

  template_url = model->Add(std::make_unique<TemplateURL>(data_fake_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  tick_clock_.SetNowTicks(base::TimeTicks::Now());
  tick_clock_.Advance(base::Seconds(10000));

  GetSearchEnginePreconnector()->SetTickClockForTesting(&tick_clock_);

  // The keyed service may already have preconnected to the previous DSE.
  preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()] = 0;
  if (load_page()) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                             GetTestURL(kSearchURLWithQuery)));
  }

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  if (!skip_in_background() || load_page()) {
    WaitForPreresolveCountForURL(fake_search_url, 1);
  }

  // If preconnects are skipped in background and no web contents is in
  // foreground, then no preconnect should happen.
  EXPECT_EQ(skip_in_background() && !load_page() ? 0 : 1,
            preresolve_counts_[fake_search_url]);
  EXPECT_EQ(load_page() ? 1 : 0,
            preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()]);
}

class SearchEnginePreconnectorKeepSocketBrowserTest
    : public SearchEnginePreconnectorBrowserTest {
 public:
  SearchEnginePreconnectorKeepSocketBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}}},
        {});
  }

  ~SearchEnginePreconnectorKeepSocketBrowserTest() override = default;
};

// TODO(https://crbug.com/507121988): Re-enable once the test is fixed.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#define MAYBE_SocketWarmForSearch DISABLED_SocketWarmForSearch
#else
#define MAYBE_SocketWarmForSearch SocketWarmForSearch
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorKeepSocketBrowserTest,
                       MAYBE_SocketWarmForSearch) {
  // Verifies that a navigation to search will use a warm socket.
  constexpr char16_t kShortName[] = u"test";
  constexpr char kSearchURL[] = "/anchors_different_area.html?q={searchTerms}";
  constexpr char kSearchURLWithQuery[] = "/anchors_different_area.html?q=porgs";

  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data;
  data.SetShortName(kShortName);
  data.SetKeyword(data.short_name());
  data.SetURL(GetTestURL(kSearchURL).spec());
  data.preconnect_to_search_url = true;

  // Set the DSE to the test URL.
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  // Put the fake search URL to be preconnected in foreground.
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  WaitForPreresolveCountForURL(GetTestURL(kSearchURL), 1);

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetTestURL(kSearchURLWithQuery)));

  auto ukm_recorder = std::make_unique<ukm::TestAutoSetUkmRecorder>();

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

  const auto& entries =
      ukm_recorder->GetMergedEntriesByName(ukm::builders::PageLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());

  for (const auto& kv : entries) {
    EXPECT_TRUE(ukm_recorder->EntryHasMetric(
        kv.second.get(),
        ukm::builders::PageLoad::kMainFrameResource_SocketReusedName));
  }
}

class SearchEnginePreconnectorDesktopAutoStartBrowserTest
    : public SearchEnginePreconnectorBrowserTest {
 public:
  SearchEnginePreconnectorDesktopAutoStartBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {features::kPreconnectToSearch, {{"startup_delay_ms", "0"}}},
        },
        {});
  }

  ~SearchEnginePreconnectorDesktopAutoStartBrowserTest() override = default;
};

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorDesktopAutoStartBrowserTest,
                       AutoStartDesktop) {
  // Verifies that the default search is preconnected.
  WaitForPreresolveCountForURL(GURL(kGoogleSearch), 1);
}

class SearchEnginePreconnectorEnabledOnlyBrowserTest
    : public SearchEnginePreconnectorBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SearchEnginePreconnectorEnabledOnlyBrowserTest() {
    {
      std::vector<base::test::FeatureRefAndParams> enabled_features{
          {features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}}};

      std::vector<base::test::FeatureRef> disabled_features;
      if (PreconnectFromKeyedServiceEnabled()) {
        enabled_features.push_back(
            {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
      } else {
        disabled_features.emplace_back(features::kPreconnectFromKeyedService);
      }

      feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                  disabled_features);
    }
  }

  bool PreconnectFromKeyedServiceEnabled() const override { return GetParam(); }

  ~SearchEnginePreconnectorEnabledOnlyBrowserTest() override = default;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SearchEnginePreconnectorEnabledOnlyBrowserTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(SearchEnginePreconnectorEnabledOnlyBrowserTest,
                       AllowedSearch) {
  constexpr char16_t kShortName[] = u"test";
  constexpr char kSearchURL[] = "/anchors_different_area.html?q={searchTerms}";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data;
  data.SetShortName(kShortName);
  data.SetKeyword(data.short_name());
  data.SetURL(GetTestURL(kSearchURL).spec());
  data.preconnect_to_search_url = false;

  // Set the DSE to the test URL.
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  template_url = model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Preconnect should occur for Google search.
  EXPECT_EQ(1, preresolve_counts_[search_url]);

  // No preconnects should have been issued for the test URL.
  EXPECT_EQ(0, preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()]);
}

}  // namespace

class SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest
    : public SearchEnginePreconnectorBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}},
        {net::features::kSearchEnginePreconnect2,
         {{"FallbackInLowPowerMode", "true"}}},
        {net::features::kQuicPreconnectInitialRtt,
         {{"QuicPreconnectInitialRttParam", "30ms"}}},
        {net::features::kPreconnectPriorityBoost,
         {{"PreconnectInitialPriority", "medium"}}}};
    battery::OverrideIsBatterySaverEnabledForTesting(false);

    std::vector<base::test::FeatureRef> disabled_features{
        {features::kAdjustPreconnectRetryInterval}};

    if (PreconnectFromKeyedServiceEnabled()) {
      enabled_features.push_back(
          {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
    } else {
      disabled_features.emplace_back(features::kPreconnectFromKeyedService);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  ~SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest() override {
    battery::ResetIsBatterySaverEnabledForTesting();
  }

  void SetUpOnMainThread() override {
    SearchEnginePreconnector* preconnector = GetSearchEnginePreconnector();
    ASSERT_TRUE(preconnector);
    preconnector->ResetStateForTesting();

    SearchEnginePreconnectorBrowserTest::SetUpOnMainThread();

    for (auto& [url, count] : preresolve_counts_) {
      count = 0;
    }
    remote_.reset();
  }

  bool PreconnectFromKeyedServiceEnabled() const override { return GetParam(); }
};

class SearchEnginePreconnectorWithResetConnectionFailureOnSessionUsedBrowserTest
    : public SearchEnginePreconnectorBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SearchEnginePreconnectorWithResetConnectionFailureOnSessionUsedBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}},
        {net::features::kSearchEnginePreconnect2,
         {{"FallbackInLowPowerMode", "true"}}},
        {features::kResetConnectionFailureOnSessionUsed, {}}};
    battery::OverrideIsBatterySaverEnabledForTesting(false);

    std::vector<base::test::FeatureRef> disabled_features{
        {features::kAdjustPreconnectRetryInterval}};

    if (PreconnectFromKeyedServiceEnabled()) {
      enabled_features.push_back(
          {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
    } else {
      disabled_features.emplace_back(features::kPreconnectFromKeyedService);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  void SetUpOnMainThread() override {
    SearchEnginePreconnector* preconnector = GetSearchEnginePreconnector();
    ASSERT_TRUE(preconnector);
    preconnector->ResetStateForTesting();

    SearchEnginePreconnectorBrowserTest::SetUpOnMainThread();

    for (auto& [url, count] : preresolve_counts_) {
      count = 0;
    }
    remote_.reset();
  }

  bool PreconnectFromKeyedServiceEnabled() const override { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SearchEnginePreconnectorWithResetConnectionFailureOnSessionUsedBrowserTest,
    ::testing::Bool());

INSTANTIATE_TEST_SUITE_P(
    All,
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    ::testing::Bool());

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearch) {
  constexpr char16_t kShortName[] = u"test";
  constexpr char kSearchURL[] = "/anchors_different_area.html?q={searchTerms}";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data;
  data.SetShortName(kShortName);
  data.SetKeyword(data.short_name());
  data.SetURL(GetTestURL(kSearchURL).spec());
  data.preconnect_to_search_url = false;

  // Set the DSE to the test URL.
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  template_url = model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Preconnect should occur for Google search.
  EXPECT_LE(1, preresolve_counts_[search_url]);

  // No preconnects should have been issued for the test URL.
  EXPECT_EQ(0, preresolve_counts_[GetTestURL("/").DeprecatedGetOriginAsURL()]);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnClose) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->SetIsShortSessionForTesting(
      /*is_short_session=*/false);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a Session Close. This should trigger a reattempt.
  GetSearchEnginePreconnector()->OnSessionClosed(
      /*was_ever_used_to_create_streams=*/true);
  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);

  // Since this is not a short session, we should be resetting the value.
  EXPECT_EQ(0, GetSearchEnginePreconnector()
                   ->GetConsecutiveConnectionFailureForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnCloseWithShortSession) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->SetIsShortSessionForTesting(
      /*is_short_session=*/true);

  int failure_before_testing =
      GetSearchEnginePreconnector()
          ->GetConsecutiveConnectionFailureForTesting();

  base::HistogramTester histogram_tester;
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a Session Close. This should trigger a reattempt.
  GetSearchEnginePreconnector()->OnSessionClosed(
      /*was_ever_used_to_create_streams=*/false);
  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);

  // Since this is a short session and not used, we should increment the value.
  EXPECT_EQ(1, GetSearchEnginePreconnector()
                       ->GetConsecutiveConnectionFailureForTesting() -
                   failure_before_testing);

  histogram_tester.ExpectUniqueSample(
      "NavigationPredictor.SearchEnginePreconnector."
      "TriggerEvent",
      static_cast<int>(
          SearchEnginePreconnector::PreconnectTriggerEvent::kSessionClosed),
      1);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithResetConnectionFailureOnSessionUsedBrowserTest,
    PreconnectSearchAfterOnCloseWithShortSessionAndUsed) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->SetIsShortSessionForTesting(
      /*is_short_session=*/true);

  // Artificially increment failure count to test if it resets.
  GetSearchEnginePreconnector()->SetConsecutiveFailureForTesting(1);
  ASSERT_EQ(1, GetSearchEnginePreconnector()
                   ->GetConsecutiveConnectionFailureForTesting());

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a Session Close with was_ever_used_to_create_streams=true.
  // This should trigger a reattempt and reset failure count.
  GetSearchEnginePreconnector()->OnSessionClosed(
      /*was_ever_used_to_create_streams=*/true);
  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);

  // Since was_ever_used_to_create_streams=true, failure count should be reset
  // to 0.
  EXPECT_EQ(0, GetSearchEnginePreconnector()
                   ->GetConsecutiveConnectionFailureForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnCloseWithShortSessionAndUsed_FeatureDisabled) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->SetIsShortSessionForTesting(
      /*is_short_session=*/true);

  // Artificially increment failure count to test if it resets.
  GetSearchEnginePreconnector()->SetConsecutiveFailureForTesting(1);
  ASSERT_EQ(1, GetSearchEnginePreconnector()
                   ->GetConsecutiveConnectionFailureForTesting());

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a Session Close with was_ever_used_to_create_streams=true.
  // This should trigger a reattempt but NOT reset failure count because feature
  // is disabled.
  GetSearchEnginePreconnector()->OnSessionClosed(
      /*was_ever_used_to_create_streams=*/true);
  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);

  // Since feature is disabled, failure count should NOT be reset, it should
  // increment!
  EXPECT_EQ(2, GetSearchEnginePreconnector()
                   ->GetConsecutiveConnectionFailureForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnFailure) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  int failure_before_testing =
      GetSearchEnginePreconnector()
          ->GetConsecutiveConnectionFailureForTesting();

  base::HistogramTester histogram_tester;
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a connection failure. This should trigger a reattempt.
  GetSearchEnginePreconnector()->OnConnectionFailed();
  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);

  // Since this is a short session, we should be resetting the value.
  EXPECT_EQ(1, GetSearchEnginePreconnector()
                       ->GetConsecutiveConnectionFailureForTesting() -
                   failure_before_testing);

  histogram_tester.ExpectUniqueSample(
      "NavigationPredictor.SearchEnginePreconnector."
      "TriggerEvent",
      static_cast<int>(
          SearchEnginePreconnector::PreconnectTriggerEvent::kConnectionFailed),
      1);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnConnect) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  base::HistogramTester histogram_tester;
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a new connection. This should trigger a reattempt.
  GetSearchEnginePreconnector()->OnNetworkEvent(
      net::NetworkChangeEvent::kConnected);
  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);

  histogram_tester.ExpectUniqueSample(
      "NavigationPredictor.SearchEnginePreconnector."
      "TriggerEvent",
      static_cast<int>(
          SearchEnginePreconnector::PreconnectTriggerEvent::kNetworkEvent),
      1);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    CalculateBackoffMultiplier) {
  GetSearchEnginePreconnector()->StopPreconnecting();

  int failures = 0;
  for (; failures < std::numeric_limits<int32_t>::digits; failures++) {
    GetSearchEnginePreconnector()->SetConsecutiveFailureForTesting(failures);
    ASSERT_EQ(failures, GetSearchEnginePreconnector()
                            ->GetConsecutiveConnectionFailureForTesting());
    ASSERT_EQ(1 << failures,
              GetSearchEnginePreconnector()->CalculateBackoffMultiplier());
  }

  GetSearchEnginePreconnector()->SetConsecutiveFailureForTesting(failures);
  ASSERT_EQ(failures, GetSearchEnginePreconnector()
                          ->GetConsecutiveConnectionFailureForTesting());
  ASSERT_EQ(1 << (std::numeric_limits<int32_t>::digits - 1),
            GetSearchEnginePreconnector()->CalculateBackoffMultiplier());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnClosedViaMojoPipe) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a new connection. This should trigger a reattempt.
  remote_->OnSessionClosed(/*was_ever_used_to_create_streams=*/true);

  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnFailureViaMojoPipe) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a new connection. This should trigger a reattempt.
  remote_->OnConnectionFailed();

  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchAfterOnNetworkEventViaMojoPipoe) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually trigger a new connection. This should trigger a reattempt.
  remote_->OnNetworkEvent(net::NetworkChangeEvent::kConnected);

  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    PreconnectSearchOnMojoPipeDisconnect) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  // Manually unbind to trigger a new preconnect
  ASSERT_TRUE(remote_.is_bound());
  remote_.Unbind().reset();

  WaitForPreresolveCountForURL(search_url, 2);

  // Preconnect should occur for Google search.
  EXPECT_EQ(2, preresolve_counts_[search_url]);
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest,
    CheckConnectionKeepAliveConfig) {
  absl::Cleanup reset_battery_saver = [] {
    battery::ResetIsBatterySaverEnabledForTesting();
  };

  auto config = GetSearchEnginePreconnector()->GetConnectionKeepAliveConfig();
  EXPECT_TRUE(config.enable_connection_keep_alive);
  EXPECT_EQ(config.initial_rtt, base::Milliseconds(30));
  EXPECT_EQ(config.preconnect_priority, net::RequestPriority::MEDIUM);

  battery::OverrideIsBatterySaverEnabledForTesting(true);

  config = GetSearchEnginePreconnector()->GetConnectionKeepAliveConfig();
  EXPECT_FALSE(config.enable_connection_keep_alive);
  EXPECT_EQ(config.idle_timeout, base::Seconds(60));
  EXPECT_EQ(config.initial_rtt, base::TimeDelta());
  EXPECT_EQ(config.preconnect_priority, net::RequestPriority::MEDIUM);
}

class SearchEnginePreconnectorWithBindReceiversEverytimeFeatureBrowserTest
    : public SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest {
 public:
  SearchEnginePreconnectorWithBindReceiversEverytimeFeatureBrowserTest() {
    feature_list_.Reset();
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}},
        {net::features::kSearchEnginePreconnect2,
         {{"FallbackInLowPowerMode", "true"}}},
        {features::kRebindPreconnectReceivers, {}}};
    battery::OverrideIsBatterySaverEnabledForTesting(false);

    std::vector<base::test::FeatureRef> disabled_features;

    if (PreconnectFromKeyedServiceEnabled()) {
      enabled_features.push_back(
          {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
    } else {
      disabled_features.emplace_back(features::kPreconnectFromKeyedService);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SearchEnginePreconnectorWithBindReceiversEverytimeFeatureBrowserTest,
    ::testing::Bool());

// TODO(crbug.com/506949513): Flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_BindNewRemoteOnEachPreconnect \
  DISABLED_BindNewRemoteOnEachPreconnect
#else
#define MAYBE_BindNewRemoteOnEachPreconnect BindNewRemoteOnEachPreconnect
#endif
IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithBindReceiversEverytimeFeatureBrowserTest,
    MAYBE_BindNewRemoteOnEachPreconnect) {
  constexpr char16_t kShortName[] = u"test";
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);
  ASSERT_TRUE(model->loaded());

  TemplateURLData data_allowed_search;
  data_allowed_search.SetShortName(kShortName);
  data_allowed_search.SetKeyword(data_allowed_search.short_name());
  data_allowed_search.SetURL(kGoogleSearch);
  data_allowed_search.preconnect_to_search_url = true;

  auto* template_url =
      model->Add(std::make_unique<TemplateURL>(data_allowed_search));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);

  const GURL search_url = template_url->GenerateSearchURL({});
  WaitForPreresolveCountForURL(search_url, 1);

  ASSERT_TRUE(remote_.is_bound());
  mojo::Remote<network::mojom::ConnectionChangeObserverClient> remote_1 =
      std::move(remote_);

  ASSERT_FALSE(remote_.is_bound());
  ASSERT_TRUE(remote_1.is_bound());

  base::RunLoop disconnect_run_loop;
  remote_1.set_disconnect_handler(disconnect_run_loop.QuitClosure());

  GetSearchEnginePreconnector()->OnSessionClosed(
      /*was_ever_used_to_create_streams=*/true);
  WaitForPreresolveCountForURL(search_url, 2);

  disconnect_run_loop.Run();
  ASSERT_FALSE(remote_1.is_connected());

  remote_1.reset_on_disconnect();

  EXPECT_FALSE(remote_1.is_bound());
  EXPECT_TRUE(remote_.is_bound());
}

class
    SearchEnginePreconnectorWithAdjustPreconnectRetryIntervalFeatureBrowserTest
    : public SearchEnginePreconnectorWithPreconnect2FeatureBrowserTest {
 public:
  constexpr static double kBackoffMultiplier = 2.0;
  SearchEnginePreconnectorWithAdjustPreconnectRetryIntervalFeatureBrowserTest() {
    feature_list_.Reset();
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch, {{"startup_delay_ms", "1000000"}}},
        {net::features::kSearchEnginePreconnect2,
         {{"FallbackInLowPowerMode", "true"}}},
        {features::kAdjustPreconnectRetryInterval,
         {{"kPreconnectBackoffMultiplier",
           base::NumberToString(kBackoffMultiplier)}}}};

    std::vector<base::test::FeatureRef> disabled_features;

    if (PreconnectFromKeyedServiceEnabled()) {
      enabled_features.push_back(
          {features::kPreconnectFromKeyedService, {{"run_on_otr", "false"}}});
    } else {
      disabled_features.emplace_back(features::kPreconnectFromKeyedService);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SearchEnginePreconnectorWithAdjustPreconnectRetryIntervalFeatureBrowserTest,
    ::testing::Bool());

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorWithAdjustPreconnectRetryIntervalFeatureBrowserTest,
    CalculateBackoffMultiplier) {
  GetSearchEnginePreconnector()->StopPreconnecting();

  for (int failures = 0; base::ClampedNumeric<int32_t>(
                             std::pow(kBackoffMultiplier, failures - 1)) <
                         std::numeric_limits<int32_t>::max();
       failures++) {
    GetSearchEnginePreconnector()->SetConsecutiveFailureForTesting(failures);
    ASSERT_EQ(failures, GetSearchEnginePreconnector()
                            ->GetConsecutiveConnectionFailureForTesting());
    ASSERT_EQ(base::ClampedNumeric<int32_t>(
                  std::pow(kBackoffMultiplier, failures - 1)),
              GetSearchEnginePreconnector()->CalculateBackoffMultiplier());
  }
}

namespace {

class KeepAliveCapturingNetworkContext : public network::TestNetworkContext {
 public:
  void PreconnectSockets(
      uint32_t num_streams,
      const GURL& url,
      network::mojom::CredentialsMode credentials_mode,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      const base::UnguessableToken& network_restrictions_id,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      const std::optional<net::ConnectionKeepAliveConfig>& keepalive_config,
      mojo::PendingRemote<network::mojom::ConnectionChangeObserverClient>
          observer_client) override {
    last_url_ = url;
    last_keepalive_config_ = keepalive_config;
    preconnect_called_ = true;
  }

  bool preconnect_called() const { return preconnect_called_; }
  const GURL& last_url() const { return last_url_; }
  const std::optional<net::ConnectionKeepAliveConfig>& last_keepalive_config()
      const {
    return last_keepalive_config_;
  }

 private:
  bool preconnect_called_ = false;
  GURL last_url_;
  std::optional<net::ConnectionKeepAliveConfig> last_keepalive_config_;
};

class SearchEnginePreconnectorKeepAliveConfigBrowserTestBase
    : public SearchEnginePreconnectorBrowserTest {
 public:
  void SetUpOnMainThread() override {
    SearchEnginePreconnector* preconnector = GetSearchEnginePreconnector();
    ASSERT_TRUE(preconnector);
    preconnector->ResetStateForTesting();

    SearchEnginePreconnectorBrowserTest::SetUpOnMainThread();
    battery::OverrideIsBatterySaverEnabledForTesting(false);
    ASSERT_NO_FATAL_FAILURE(SetUpFakeHttpsSearchEngine());

    network_context_receiver_.emplace(
        &capturing_network_context_,
        network_context_remote_.BindNewPipeAndPassReceiver());
    preconnector->GetPreconnectManager().SetNetworkContextForTesting(
        network_context_remote_.get());
  }

  void TearDownOnMainThread() override {
    if (SearchEnginePreconnector* preconnector =
            GetSearchEnginePreconnector()) {
      preconnector->ResetStateForTesting();
    }
    network_context_remote_.reset();
    network_context_receiver_.reset();
    battery::ResetIsBatterySaverEnabledForTesting();
    SearchEnginePreconnectorBrowserTest::TearDownOnMainThread();
  }

 protected:
  static net::ConnectionKeepAliveConfig DefaultKeepAliveConfig() {
    net::ConnectionKeepAliveConfig config;
    config.idle_timeout =
        base::Seconds(net::features::kIdleTimeoutInSeconds.default_value);
    config.ping_interval =
        base::Seconds(net::features::kPingIntervalInSeconds.default_value);
    config.enable_connection_keep_alive = true;
    config.quic_connection_options =
        net::features::kQuicConnectionOptions.default_value;
    return config;
  }

  void SetUpFakeHttpsSearchEngine() {
    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(model);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);
    ASSERT_TRUE(model->loaded());

    TemplateURLData data;
    data.SetShortName(u"https_engine");
    data.SetKeyword(data.short_name());
    data.SetURL("https://www.fakesearch.com/search?q={searchTerms}");
    data.preconnect_to_search_url = true;
    TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(template_url);
    model->SetUserSelectedDefaultSearchProvider(template_url);
  }

  KeepAliveCapturingNetworkContext capturing_network_context_;
  std::optional<mojo::Receiver<network::mojom::NetworkContext>>
      network_context_receiver_;
  mojo::Remote<network::mojom::NetworkContext> network_context_remote_;
};

class SearchEnginePreconnectorLifecycleBrowserTest
    : public SearchEnginePreconnectorKeepAliveConfigBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  SearchEnginePreconnectorLifecycleBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kPreconnectToSearch,
          {{"skip_in_background", GetParam() ? "true" : "false"},
           {"startup_delay_ms", "1000000"}}},
         {features::kPreconnectManagerDirectFastPath, {}}},
        {});
  }

  void SetUpOnMainThread() override {
    SearchEnginePreconnectorKeepAliveConfigBrowserTestBase::SetUpOnMainThread();
    tick_clock_.SetNowTicks(base::TimeTicks::Now());
    GetSearchEnginePreconnector()->SetTickClockForTesting(&tick_clock_);
  }

 protected:
  base::SimpleTestTickClock tick_clock_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SearchEnginePreconnectorLifecycleBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(SearchEnginePreconnectorLifecycleBrowserTest,
                       BackgroundSkipDoesNotScheduleRetries) {
  auto* preconnector = GetSearchEnginePreconnector();
  tick_clock_.Advance(base::Minutes(3));
  ASSERT_FALSE(preconnector->IsBrowserAppLikelyInForeground());

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_EQ(!GetParam(), preconnector->IsReconnectObserverBoundForTesting());
  network_context_remote_.FlushForTesting();

  EXPECT_EQ(!GetParam(), capturing_network_context_.preconnect_called());
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());
  EXPECT_EQ(0, preconnector->GetConsecutiveConnectionFailureForTesting());

  preconnector->OnWebContentsVisibilityChanged(
      browser()->tab_strip_model()->GetActiveWebContents(), true);
  network_context_remote_.FlushForTesting();

  EXPECT_TRUE(capturing_network_context_.preconnect_called());
  EXPECT_EQ(1, preresolve_counts_[GURL(kFakeSearch)]);
  EXPECT_TRUE(remote_.is_bound());
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());
}

IN_PROC_BROWSER_TEST_P(SearchEnginePreconnectorLifecycleBrowserTest,
                       StopIgnoresCallbacksAndCanRestart) {
  auto* preconnector = GetSearchEnginePreconnector();
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  network_context_remote_.FlushForTesting();
  ASSERT_TRUE(remote_.is_bound());
  ASSERT_EQ(1, preresolve_counts_[GURL(kFakeSearch)]);

  preconnector->OnConnectionFailed();
  ASSERT_TRUE(preconnector->IsPreconnectTimerRunningForTesting());
  const int failures_before_stop =
      preconnector->GetConsecutiveConnectionFailureForTesting();

  preconnector->StopPreconnecting();
  remote_.FlushForTesting();
  EXPECT_FALSE(remote_.is_connected());
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());

  preconnector->OnConnectionFailed();
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());
  preconnector->OnSessionClosed(/*was_ever_used_to_create_streams=*/false);
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());
  preconnector->OnNetworkEvent(net::NetworkChangeEvent::kConnected);
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());
  EXPECT_EQ(failures_before_stop,
            preconnector->GetConsecutiveConnectionFailureForTesting());

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  network_context_remote_.FlushForTesting();
  ASSERT_TRUE(remote_.is_connected());
  EXPECT_EQ(2, preresolve_counts_[GURL(kFakeSearch)]);

  remote_->OnConnectionFailed();
  WaitForPreresolveCountForURL(GURL(kFakeSearch), 3);
}

class SearchEnginePreconnectorInitialRttBrowserTest
    : public SearchEnginePreconnectorKeepAliveConfigBrowserTestBase {
 public:
  SearchEnginePreconnectorInitialRttBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch,
         {{"skip_in_background", "false"}, {"startup_delay_ms", "3600000"}}},
        {::features::kPreconnectManagerDirectFastPath, {}},
        {net::features::kQuicPreconnectInitialRtt,
         {{"QuicPreconnectInitialRttParam", "30ms"}}},
        {net::features::kSearchEnginePreconnect2,
         {{"FallbackInLowPowerMode", "true"}}}};
    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }
};

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorInitialRttBrowserTest,
                       SetsInitialRtt) {
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);
  network_context_remote_.FlushForTesting();

  ASSERT_TRUE(capturing_network_context_.preconnect_called());
  EXPECT_EQ(capturing_network_context_.last_url(), GURL(kFakeSearch));

  net::ConnectionKeepAliveConfig expected = DefaultKeepAliveConfig();
  expected.initial_rtt = base::Milliseconds(30);
  EXPECT_EQ(capturing_network_context_.last_keepalive_config(), expected);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorInitialRttBrowserTest,
                       SuppressesPreconnectInLowPowerMode) {
  battery::OverrideIsBatterySaverEnabledForTesting(true);
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);
  network_context_remote_.FlushForTesting();

  EXPECT_FALSE(capturing_network_context_.preconnect_called());
}

class SearchEnginePreconnectorInvalidKeepAliveTimeoutsBrowserTest
    : public SearchEnginePreconnectorKeepAliveConfigBrowserTestBase,
      public ::testing::WithParamInterface<
          std::pair<const char*, const char*>> {
 public:
  SearchEnginePreconnectorInvalidKeepAliveTimeoutsBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kPreconnectToSearch,
          {{"skip_in_background", "false"}, {"startup_delay_ms", "3600000"}}},
         {::features::kPreconnectManagerDirectFastPath, {}},
         {net::features::kQuicPreconnectInitialRtt,
          {{"QuicPreconnectInitialRttParam", "30ms"}}},
         {net::features::kSearchEnginePreconnect2,
          {{"IdleTimeoutInSeconds", GetParam().first},
           {"PingIntervalInSeconds", GetParam().second}}}},
        {});
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SearchEnginePreconnectorInvalidKeepAliveTimeoutsBrowserTest,
    ::testing::Values(
        // `PingIntervalInSeconds=29` equals `IdleTimeoutInSeconds - 1` (`29`),
        // violating `effective_ping_interval < idle_timeout - 1s`.
        std::make_pair("30", "29"),
        // Negative `PingIntervalInSeconds` must fail `IsValid()` and fall back
        // to `default_value` (`27s`) rather than clamping to `0s`.
        std::make_pair("30", "-5")));

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorInvalidKeepAliveTimeoutsBrowserTest,
    FallsBackToDefaultTimeoutsWithoutDisconnectingNetworkContext) {
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);
  network_context_remote_.FlushForTesting();

  EXPECT_TRUE(network_context_remote_.is_connected());
  ASSERT_TRUE(capturing_network_context_.preconnect_called());
  EXPECT_EQ(capturing_network_context_.last_url(), GURL(kFakeSearch));

  net::ConnectionKeepAliveConfig expected = DefaultKeepAliveConfig();
  expected.initial_rtt = base::Milliseconds(30);
  EXPECT_EQ(capturing_network_context_.last_keepalive_config(), expected);
}

class SearchEnginePreconnectorPriorityBoostBrowserTest
    : public SearchEnginePreconnectorKeepAliveConfigBrowserTestBase {
 public:
  SearchEnginePreconnectorPriorityBoostBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kPreconnectToSearch,
         {{"skip_in_background", "false"}, {"startup_delay_ms", "3600000"}}},
        {::features::kPreconnectManagerDirectFastPath, {}},
        {net::features::kPreconnectPriorityBoost,
         {{"PreconnectInitialPriority", "medium"}}}};
    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }
};

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPriorityBoostBrowserTest,
                       SetsPreconnectPriorityInKeepAliveConfig) {
  GetSearchEnginePreconnector()->StartPreconnecting(
      /*with_startup_delay=*/false);
  network_context_remote_.FlushForTesting();

  ASSERT_TRUE(capturing_network_context_.preconnect_called());
  EXPECT_EQ(capturing_network_context_.last_url(), GURL(kFakeSearch));

  net::ConnectionKeepAliveConfig expected = DefaultKeepAliveConfig();
  expected.preconnect_priority = net::RequestPriority::MEDIUM;
  EXPECT_EQ(capturing_network_context_.last_keepalive_config(), expected);
}

}  // namespace

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
class SearchEnginePreconnectorDeviceBoundSessionBrowserTest
    : public SearchEnginePreconnectorBrowserTest {
 public:
  SearchEnginePreconnectorDeviceBoundSessionBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kDeviceBoundSessionsDsePrewarmer, {}},
         {features::kPreconnectToSearch,
          {{"skip_in_background", "false"}, {"startup_delay_ms", "0"}}}},
        {});
  }

  void SetUpOnMainThread() override {
    SearchEnginePreconnectorBrowserTest::SetUpOnMainThread();
    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(model);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);
    ASSERT_TRUE(model->loaded());
  }

  void TearDownOnMainThread() override {
    browser()
        ->GetProfile()
        ->GetDefaultStoragePartition()
        ->OverrideDeviceBoundSessionManagerForTesting(nullptr);
    SearchEnginePreconnectorBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorDeviceBoundSessionBrowserTest,
                       PrewarmsDeviceBoundSessionOnStart) {
  auto mock_manager =
      std::make_unique<network::MockDeviceBoundSessionManager>();

  base::RunLoop run_loop;
  EXPECT_CALL(*mock_manager, PrewarmSessionsForUrl)
      .WillOnce([&run_loop](const GURL& url,
                            network::mojom::DeviceBoundSessionManager::
                                PrewarmSessionsForUrlCallback callback) {
        std::move(callback).Run({}, std::nullopt);
        run_loop.Quit();
      });

  auto* preconnector =
      SearchEnginePreconnectorKeyedServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(preconnector);

  // Stop preconnector so the pre-existing pre-warmer is destroyed before we
  // replace the proxy.
  preconnector->StopPreconnecting();

  browser()
      ->GetProfile()
      ->GetDefaultStoragePartition()
      ->OverrideDeviceBoundSessionManagerForTesting(std::move(mock_manager));

  preconnector->StartPreconnecting(/*with_startup_delay=*/true);

  run_loop.Run();
  EXPECT_TRUE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorDeviceBoundSessionBrowserTest,
                       DoesNotPrewarmWhenSearchSuggestDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSearchSuggestEnabled,
                                                  false);

  auto mock_manager =
      std::make_unique<network::MockDeviceBoundSessionManager>();

  EXPECT_CALL(*mock_manager, PrewarmSessionsForUrl).Times(0);

  auto* preconnector =
      SearchEnginePreconnectorKeyedServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(preconnector);
  preconnector->StopPreconnecting();

  browser()
      ->GetProfile()
      ->GetDefaultStoragePartition()
      ->OverrideDeviceBoundSessionManagerForTesting(std::move(mock_manager));

  preconnector->StartPreconnecting(/*with_startup_delay=*/true);

  EXPECT_FALSE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorDeviceBoundSessionBrowserTest,
                       PrewarmerCancelledWhenStopped) {
  auto mock_manager =
      std::make_unique<network::MockDeviceBoundSessionManager>();

  base::RunLoop run_loop;
  EXPECT_CALL(*mock_manager, PrewarmSessionsForUrl)
      .WillOnce([&run_loop](const GURL& url,
                            network::mojom::DeviceBoundSessionManager::
                                PrewarmSessionsForUrlCallback callback) {
        // Schedule next prewarm in 10 seconds.
        std::move(callback).Run({}, base::Time::Now() + base::Seconds(10));
        run_loop.Quit();
      });

  auto* preconnector =
      SearchEnginePreconnectorKeyedServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(preconnector);
  preconnector->StopPreconnecting();

  browser()
      ->GetProfile()
      ->GetDefaultStoragePartition()
      ->OverrideDeviceBoundSessionManagerForTesting(std::move(mock_manager));

  preconnector->StartPreconnecting(/*with_startup_delay=*/true);
  run_loop.Run();
  EXPECT_TRUE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());

  // Stop preconnector (e.g. when app goes to background).
  preconnector->StopPreconnecting();
  EXPECT_FALSE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorDeviceBoundSessionBrowserTest,
                       DoesNotPrewarmWhenDseIsHttp) {
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);

  TemplateURLData data;
  data.SetShortName(u"http_engine");
  data.SetKeyword(data.short_name());
  data.SetURL("http://example.com/search?q={searchTerms}");
  data.preconnect_to_search_url = true;

  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  auto mock_manager =
      std::make_unique<network::MockDeviceBoundSessionManager>();
  EXPECT_CALL(*mock_manager, PrewarmSessionsForUrl).Times(0);

  auto* preconnector =
      SearchEnginePreconnectorKeyedServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(preconnector);
  preconnector->StopPreconnecting();

  browser()
      ->GetProfile()
      ->GetDefaultStoragePartition()
      ->OverrideDeviceBoundSessionManagerForTesting(std::move(mock_manager));

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);

  EXPECT_FALSE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());
}

std::string ModeToString(features::DsePrewarmerLifetime mode) {
  switch (mode) {
    case features::DsePrewarmerLifetime::kFollowPreconnector:
      return "follow-preconnector";
    case features::DsePrewarmerLifetime::kStickyRespectingPrefs:
      return "sticky-respecting-prefs";
    case features::DsePrewarmerLifetime::kSticky:
      return "sticky";
  }
}

void InitDeviceBoundSessionPrewarmerFeatureList(
    base::test::ScopedFeatureList& feature_list,
    features::DsePrewarmerLifetime mode) {
  feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{features::kDeviceBoundSessionsDsePrewarmer,
        {{features::kDeviceBoundSessionsDsePrewarmerMode.name,
          ModeToString(mode)}}},
       {features::kPreconnectToSearch,
        {{"skip_in_background", "false"},
         // Keep the startup timer from firing during the test.
         {"startup_delay_ms", "3600000"}}},
       {net::features::kDeviceBoundSessions, {}}},
      /*disabled_features=*/{});
}

// Parameterized over the DSE prewarmer mode.
class SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest
    : public SearchEnginePreconnectorBrowserTest,
      public ::testing::WithParamInterface<features::DsePrewarmerLifetime> {
 public:
  using Mode = features::DsePrewarmerLifetime;

  SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest() {
    InitDeviceBoundSessionPrewarmerFeatureList(feature_list_, GetParam());
  }

  bool IsSticky() const { return GetParam() != Mode::kFollowPreconnector; }
  bool IgnoresPrefs() const { return GetParam() == Mode::kSticky; }

 private:
  base::test::ScopedFeatureList feature_list_;
  crypto::ScopedFakeUnexportableKeyProvider scoped_key_provider_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    ::testing::Values(features::DsePrewarmerLifetime::kFollowPreconnector,
                      features::DsePrewarmerLifetime::kStickyRespectingPrefs,
                      features::DsePrewarmerLifetime::kSticky),
    [](const ::testing::TestParamInfo<features::DsePrewarmerLifetime>& info) {
      switch (info.param) {
        case features::DsePrewarmerLifetime::kFollowPreconnector:
          return "FollowPreconnector";
        case features::DsePrewarmerLifetime::kStickyRespectingPrefs:
          return "StickyRespectingPrefs";
        case features::DsePrewarmerLifetime::kSticky:
          return "Sticky";
      }
    });

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerCreatedOnStart) {
  // Use a standalone preconnector so visibility callbacks cannot bypass the
  // startup delay.
  SearchEnginePreconnector preconnector(browser()->GetProfile());
  preconnector.StartPreconnecting(/*with_startup_delay=*/true);
  EXPECT_EQ(IsSticky(),
            preconnector.HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerNotCreatedOnConstruction) {
  // A preconnector that is never started (such as the one embedded in
  // NavigationPredictorKeyedService) must not have a prewarmer in any mode.
  SearchEnginePreconnector preconnector(browser()->GetProfile());
  EXPECT_FALSE(preconnector.HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerOnStartWhenSearchSuggestDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSearchSuggestEnabled,
                                                  false);

  SearchEnginePreconnector preconnector(browser()->GetProfile());
  preconnector.StartPreconnecting(/*with_startup_delay=*/true);
  // Only the sticky mode that ignores prefs creates the prewarmer.
  EXPECT_EQ(IgnoresPrefs(),
            preconnector.HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerOnStartWhenPreloadingDisabled) {
  // Covers the "Preload pages" setting / NetworkPredictionOptions policy.
  prefetch::SetPreloadPagesState(browser()->GetProfile()->GetPrefs(),
                                 prefetch::PreloadPagesState::kNoPreloading);

  SearchEnginePreconnector preconnector(browser()->GetProfile());
  preconnector.StartPreconnecting(/*with_startup_delay=*/true);
  // Only the sticky mode that ignores prefs creates the prewarmer.
  EXPECT_EQ(IgnoresPrefs(),
            preconnector.HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerKeptWhenPreconnectSkippedOnlyIfSticky) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  ASSERT_TRUE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());

  // Disabling search suggestions makes `PreconnectDSE()` bail out early. This
  // tears down the prewarmer only in the non-sticky mode.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSearchSuggestEnabled,
                                                  false);
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);

  EXPECT_EQ(IsSticky(),
            preconnector->HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerKeptWhenStoppedOnlyIfSticky) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  ASSERT_TRUE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());

  // Stop preconnector (e.g. when app goes to background).
  preconnector->StopPreconnecting();
  EXPECT_EQ(IsSticky(),
            preconnector->HasDeviceBoundSessionPrewarmerForTesting());
}

IN_PROC_BROWSER_TEST_P(
    SearchEnginePreconnectorDeviceBoundSessionModeBrowserTest,
    PrewarmerRebuiltWhenDseChanges) {
  const GURL new_url("https://example.com/");

  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  // The prewarmer must initially exist for the original DSE.
  ASSERT_TRUE(preconnector->HasDeviceBoundSessionPrewarmerForTesting());
  const GURL initial_url =
      preconnector->GetDeviceBoundSessionPrewarmerUrlForTesting();
  ASSERT_TRUE(initial_url.is_valid());
  ASSERT_NE(initial_url, new_url);

  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  TemplateURLData data;
  data.SetShortName(u"https_engine");
  data.SetKeyword(data.short_name());
  data.SetURL("https://example.com/search?q={searchTerms}");
  data.preconnect_to_search_url = true;
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_EQ(new_url,
            preconnector->GetDeviceBoundSessionPrewarmerUrlForTesting());
}

class SearchEnginePreconnectorDeviceBoundSessionUnavailableBrowserTest
    : public SearchEnginePreconnectorBrowserTest {
 public:
  SearchEnginePreconnectorDeviceBoundSessionUnavailableBrowserTest() {
    InitDeviceBoundSessionPrewarmerFeatureList(
        feature_list_, features::DsePrewarmerLifetime::kSticky);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  crypto::ScopedNullUnexportableKeyProvider scoped_key_provider_;
};

IN_PROC_BROWSER_TEST_F(
    SearchEnginePreconnectorDeviceBoundSessionUnavailableBrowserTest,
    DoesNotCreatePrewarmerWhenSessionManagerUnavailable) {
  ASSERT_EQ(browser()
                ->GetProfile()
                ->GetDefaultStoragePartition()
                ->GetDeviceBoundSessionManager(),
            nullptr);

  SearchEnginePreconnector preconnector(browser()->GetProfile());
  preconnector.StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_FALSE(preconnector.HasDeviceBoundSessionPrewarmerForTesting());
}
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

class SearchEnginePreconnectorPrewarmDictionaryBrowserTest
    : public SearchEnginePreconnectorBrowserTest {
 public:
  SearchEnginePreconnectorPrewarmDictionaryBrowserTest()
      : SearchEnginePreconnectorPrewarmDictionaryBrowserTest(
            /*cleanup_mode=*/"hybrid",
            /*timeout=*/"30s") {}

  void SetUpOnMainThread() override {
    GetSearchEnginePreconnector()->ResetStateForTesting();
    SearchEnginePreconnectorBrowserTest::SetUpOnMainThread();
    preresolve_counts_[GURL(kGoogleSearch)] = 0;
  }

 protected:
  SearchEnginePreconnectorPrewarmDictionaryBrowserTest(
      const std::string& cleanup_mode,
      const std::string& timeout) {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {features::kSearchEnginePrewarmDictionaryOnPreconnect,
         {{"SearchEnginePrewarmDictionaryCleanupMode", cleanup_mode},
          {"SearchEnginePrewarmDictionaryTimeout", timeout}}},
        {features::kPreconnectToSearch,
         {{"skip_in_background", "false"}, {"startup_delay_ms", "1000000"}}}};
    feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       PrewarmsDictionaryOnStart) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);

  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_TRUE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  EXPECT_EQ(GURL(kGoogleSearch),
            preconnector->GetPrewarmedDictionaryURLForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kPrewarmed,
      1);

  // Stopping preconnect should immediately destroy the prewarmer and record
  // kDestroyed.
  preconnector->StopPreconnecting();
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kDestroyed,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       DoesNotPrewarmWhenSearchSuggestDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSearchSuggestEnabled,
                                                  false);

  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);

  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       DoesNotPrewarmWhenDseIsHttp) {
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);

  TemplateURLData data;
  data.SetShortName(u"http_engine");
  data.SetKeyword(data.short_name());
  data.SetURL("http://example.com/search?q={searchTerms}");
  data.preconnect_to_search_url = true;

  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);

  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       ResetsPrewarmedDictionaryWhenDseSwitchesToHttp) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  // Initially prewarm HTTPS DSE.
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());

  // Switch DSE to an HTTP URL.
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);

  TemplateURLData data;
  data.SetShortName(u"http_engine");
  data.SetKeyword(data.short_name());
  data.SetURL("http://example.com/search?q={searchTerms}");
  data.preconnect_to_search_url = true;

  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  // Preconnecting with HTTP DSE should reset the prewarmed dictionary and
  // record kDestroyed.
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kDestroyed,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       ResetsPrewarmedDictionaryWhenSearchSuggestDisabled) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  // Initially prewarm HTTPS DSE.
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());

  // Disable search suggestions.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSearchSuggestEnabled,
                                                  false);

  // Subsequent preconnect attempt should reset the prewarmed dictionary and
  // record kDestroyed.
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kDestroyed,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       HybridClosesOnSessionClosed) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_TRUE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  preconnector->OnSessionClosed(/*was_ever_used_to_create_streams=*/false);
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::
          kClosedSessionClosed,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       HybridClosesOnConnectionFailed) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_TRUE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  preconnector->OnConnectionFailed();
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::
          kClosedConnectionFailed,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       RefreshesTimerOnSecondPreconnect) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  // First preconnect initiates prewarm.
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kPrewarmed,
      1);
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kRefreshed,
      0);

  // Second preconnect for the same DSE refreshes timer.
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kRefreshed,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       DisconnectCleansUpHandleAndRecordsEvent) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_TRUE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  // Simulate Mojo pipe disconnection from NetworkContext (e.g. memory
  // pressure).
  preconnector->SimulatePrewarmedDictionaryDisconnectedForTesting();
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::
          kDisconnected,
      1);
}

IN_PROC_BROWSER_TEST_F(SearchEnginePreconnectorPrewarmDictionaryBrowserTest,
                       RePrewarmsAfterCleanupAndRebuildsWhenHttpsDseChanges) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_EQ(GURL(kGoogleSearch),
            preconnector->GetPrewarmedDictionaryURLForTesting());

  // Closing the session unbinds the handle while keeping dictionary_prewarmer_.
  preconnector->OnSessionClosed(/*was_ever_used_to_create_streams=*/false);
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  // Re-preconnecting to the same DSE after cleanup should re-prewarm via
  // Refresh() -> Prewarm().
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kPrewarmed,
      2);
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kRefreshed,
      0);

  // Switching to a different HTTPS DSE should destroy the previous
  // dictionary_prewarmer_ (recording kDestroyed) and prewarm the new URL.
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(model);
  TemplateURLData data;
  data.SetShortName(u"https_engine");
  data.SetKeyword(data.short_name());
  data.SetURL("https://example.com/search?q={searchTerms}");
  data.preconnect_to_search_url = true;
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_EQ(GURL("https://example.com/"),
            preconnector->GetPrewarmedDictionaryURLForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kDestroyed,
      1);
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kPrewarmed,
      3);
}

class SearchEnginePreconnectorPrewarmDictionaryHybridShortTimeoutBrowserTest
    : public SearchEnginePreconnectorPrewarmDictionaryBrowserTest {
 public:
  SearchEnginePreconnectorPrewarmDictionaryHybridShortTimeoutBrowserTest()
      : SearchEnginePreconnectorPrewarmDictionaryBrowserTest(
            /*cleanup_mode=*/"hybrid",
            /*timeout=*/"50ms") {}
};

IN_PROC_BROWSER_TEST_F(
    SearchEnginePreconnectorPrewarmDictionaryHybridShortTimeoutBrowserTest,
    HybridExpiresOnTimer) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_TRUE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  // Wait for the 50ms expiry timer to fire in hybrid mode.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !preconnector->HasPrewarmedDictionaryForTesting(); }));
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kExpired,
      1);
}

class SearchEnginePreconnectorPrewarmDictionaryEventsOnlyBrowserTest
    : public SearchEnginePreconnectorPrewarmDictionaryBrowserTest {
 public:
  SearchEnginePreconnectorPrewarmDictionaryEventsOnlyBrowserTest()
      : SearchEnginePreconnectorPrewarmDictionaryBrowserTest(
            /*cleanup_mode=*/"events_only",
            /*timeout=*/"30s") {}
};

IN_PROC_BROWSER_TEST_F(
    SearchEnginePreconnectorPrewarmDictionaryEventsOnlyBrowserTest,
    EventsOnlyDoesNotStartTimerAndClosesOnSessionClosed) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  // In events_only mode, no timer is running.
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  preconnector->OnSessionClosed(/*was_ever_used_to_create_streams=*/false);
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::
          kClosedSessionClosed,
      1);
}

IN_PROC_BROWSER_TEST_F(
    SearchEnginePreconnectorPrewarmDictionaryEventsOnlyBrowserTest,
    EventsOnlyClosesOnConnectionFailed) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  preconnector->OnConnectionFailed();
  EXPECT_FALSE(preconnector->HasPrewarmedDictionaryForTesting());
  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::
          kClosedConnectionFailed,
      1);
}

class SearchEnginePreconnectorPrewarmDictionaryTimerOnlyBrowserTest
    : public SearchEnginePreconnectorPrewarmDictionaryBrowserTest {
 public:
  SearchEnginePreconnectorPrewarmDictionaryTimerOnlyBrowserTest()
      : SearchEnginePreconnectorPrewarmDictionaryBrowserTest(
            /*cleanup_mode=*/"timer_only",
            /*timeout=*/"10ms") {}
};

IN_PROC_BROWSER_TEST_F(
    SearchEnginePreconnectorPrewarmDictionaryTimerOnlyBrowserTest,
    TimerOnlyIgnoresSessionClosedAndExpiresOnTimer) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  base::HistogramTester histogram_tester;
  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  EXPECT_TRUE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  // Ensure the preconnect retry backoff delay is capped at the 60s max so a
  // 50ms retry preconnect does not race with the dictionary expiry timer and
  // refresh the dictionary before RunUntil observes expiry.
  preconnector->SetConsecutiveFailureForTesting(50);

  // In timer_only mode, connection events are ignored.
  preconnector->OnSessionClosed(/*was_ever_used_to_create_streams=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());

  preconnector->OnConnectionFailed();
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());

  // Wait for the 50ms expiry timer to fire.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !preconnector->HasPrewarmedDictionaryForTesting(); }));
  EXPECT_FALSE(preconnector->IsPrewarmedDictionaryTimerRunningForTesting());

  histogram_tester.ExpectBucketCount(
      "NavigationPredictor.SearchEnginePreconnector.PrewarmDictionary.Event",
      SearchEnginePreconnector::SearchEnginePrewarmDictionaryEvent::kExpired,
      1);
}

class SearchEnginePreconnectorPrewarmDictionaryWithoutPreconnect2BrowserTest
    : public SearchEnginePreconnectorKeepAliveConfigBrowserTestBase {
 public:
  SearchEnginePreconnectorPrewarmDictionaryWithoutPreconnect2BrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kSearchEnginePrewarmDictionaryOnPreconnect,
          {{"SearchEnginePrewarmDictionaryCleanupMode", "hybrid"},
           {"SearchEnginePrewarmDictionaryTimeout", "30s"}}},
         {features::kPreconnectToSearch,
          {{"skip_in_background", "false"}, {"startup_delay_ms", "1000000"}}},
         {features::kPreconnectManagerDirectFastPath, {}}},
        {net::features::kSearchEnginePreconnect2});
  }
};

IN_PROC_BROWSER_TEST_F(
    SearchEnginePreconnectorPrewarmDictionaryWithoutPreconnect2BrowserTest,
    UsesConnectionKeepAliveWhenPreconnect2Disabled) {
  auto* preconnector = GetSearchEnginePreconnector();
  ASSERT_TRUE(preconnector);

  preconnector->StartPreconnecting(/*with_startup_delay=*/false);
  EXPECT_TRUE(preconnector->HasPrewarmedDictionaryForTesting());
  network_context_remote_.FlushForTesting();

  ASSERT_TRUE(capturing_network_context_.preconnect_called());
  EXPECT_EQ(capturing_network_context_.last_url(), GURL(kFakeSearch));

  EXPECT_EQ(capturing_network_context_.last_keepalive_config(),
            DefaultKeepAliveConfig());
  EXPECT_TRUE(remote_.is_bound());
  EXPECT_FALSE(preconnector->IsPreconnectTimerRunningForTesting());
}
