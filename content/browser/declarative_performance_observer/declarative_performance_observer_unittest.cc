// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/declarative_performance_observer/declarative_performance_observer.h"

#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_writer.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "content/browser/declarative_performance_observer/declarative_performance_observer_coordinator.h"
#include "content/browser/declarative_performance_observer/declarative_performance_observer_store.h"
#include "content/browser/preloading/prerender/prerender_host.h"
#include "content/browser/preloading/prerender/prerender_host_registry.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_handle_timing.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_storage_partition.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "content/test/storage_partition_test_helpers.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/declarative_performance_observer.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-shared.h"
#include "services/network/test/test_network_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/origin_trials/scoped_test_origin_trial_policy.h"
#include "third_party/blink/public/mojom/confidence_level.mojom-shared.h"
#include "third_party/blink/public/mojom/timing/declarative_performance_observer.mojom.h"
#include "third_party/blink/public/mojom/timing/performance_entry.mojom.h"
#include "third_party/blink/public/mojom/timing/performance_navigation_timing.mojom.h"
#include "third_party/blink/public/mojom/timing/performance_resource_timing.mojom.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "url/gurl.h"

namespace content {
namespace {

class MockDPOContentBrowserClient : public ContentBrowserClient {
 public:
  MockDPOContentBrowserClient() = default;
  ~MockDPOContentBrowserClient() override = default;

  MOCK_METHOD(void,
              LogWebFeatureForCurrentPage,
              (RenderFrameHost*, blink::mojom::WebFeature),
              (override));
};

class TestNetworkContext : public network::TestNetworkContext {
 public:
  struct Report {
    Report(const std::string& type,
           const std::string& group,
           const GURL& url,
           const std::optional<base::UnguessableToken>& reporting_source,
           base::DictValue body)
        : type(type),
          group(group),
          url(url),
          reporting_source(reporting_source),
          body(std::move(body)) {}

    std::string type;
    std::string group;
    GURL url;
    std::optional<base::UnguessableToken> reporting_source;
    base::DictValue body;
  };

  void SendReportsAndRemoveSource(
      const base::UnguessableToken& reporting_source) override {
    expired_sources_.insert(reporting_source);
  }

  void QueueReport(
      const std::string& type,
      const std::string& group,
      const GURL& url,
      const std::optional<base::UnguessableToken>& reporting_source,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      base::DictValue body) override {
    // Mirror net::ReportingCacheImpl::AddReport, which silently drops reports
    // whose reporting_source has already been marked expired by
    // SendReportsAndRemoveSource.
    if (reporting_source.has_value() &&
        expired_sources_.contains(*reporting_source)) {
      dropped_reports_due_to_expired_source_++;
      return;
    }
    reports_.emplace_back(type, group, url, reporting_source, std::move(body));
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void SendReportsForSource(
      const base::UnguessableToken& reporting_source) override {
    send_reports_for_source_calls_.push_back(reporting_source);
  }

  const std::vector<base::UnguessableToken>& send_reports_for_source_calls()
      const {
    return send_reports_for_source_calls_;
  }

  const std::vector<Report>& reports() const { return reports_; }

  const base::flat_set<base::UnguessableToken>& expired_sources() const {
    return expired_sources_;
  }

  size_t dropped_reports_due_to_expired_source() const {
    return dropped_reports_due_to_expired_source_;
  }

  void ClearReports() {
    reports_.clear();
    send_reports_for_source_calls_.clear();
    expired_sources_.clear();
    dropped_reports_due_to_expired_source_ = 0;
  }

  void SetQuitClosure(base::OnceClosure quit_closure) {
    quit_closure_ = std::move(quit_closure);
  }

 private:
  std::vector<Report> reports_;
  std::vector<base::UnguessableToken> send_reports_for_source_calls_;
  base::flat_set<base::UnguessableToken> expired_sources_;
  size_t dropped_reports_due_to_expired_source_ = 0;
  base::OnceClosure quit_closure_;
};

// The store runs its work on a background DB sequence. Round-trips one
// operation through it so that any previously posted read or write, and its
// reply, have completed.
void FlushStore(DeclarativePerformanceObserverStore* store,
                const url::Origin& origin) {
  base::RunLoop barrier;
  store->SetEarlyFailurePolicy(origin, true, barrier.QuitClosure());
  barrier.Run();
}

class DeclarativePerformanceObserverTest : public RenderViewHostTestHarness {
 public:
  DeclarativePerformanceObserverTest() {
    feature_list_.InitAndEnableFeature(
        blink::features::kDeclarativePerformanceObserver);
  }
  ~DeclarativePerformanceObserverTest() override = default;

 protected:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    storage_partition_.set_network_context(&network_context_);
  }

  void CreateObserver(NavigationHandle* navigation_handle) {
    CreateObserverFor(main_rfh(), navigation_handle);
  }

  void CreateObserverFor(RenderFrameHost* rfh,
                         NavigationHandle* navigation_handle) {
    DeclarativePerformanceObserver::CreateForCurrentDocument(rfh,
                                                             navigation_handle);
    auto* observer = DeclarativePerformanceObserver::GetForCurrentDocument(rfh);
    if (observer) {
      observer->SetStoragePartitionForTesting(&storage_partition_);
    }
  }

  const base::DictValue* FirstReportEntry() const {
    if (network_context_.reports().size() != 1u) {
      return nullptr;
    }
    const base::ListValue* entries =
        network_context_.reports()[0].body.FindList("entries");
    if (!entries || entries->empty()) {
      return nullptr;
    }
    return (*entries)[0].GetIfDict();
  }

  void CreateNavigationObserver(
      const GURL& url,
      std::vector<network::mojom::PerformanceEntryType> entry_types =
          {network::mojom::PerformanceEntryType::kNavigation},
      base::TimeTicks nav_start = base::TimeTicks()) {
    if (DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh())) {
      DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());
    }
    auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
    policy->reporting_endpoint = "telemetry";
    policy->entry_types = std::move(entry_types);
    MockNavigationHandle handle(url, main_rfh());
    handle.set_has_committed(true);
    ON_CALL(handle, GetDeclarativePerformanceObserverPolicy())
        .WillByDefault(testing::Return(policy.get()));
    if (!nav_start.is_null()) {
      ON_CALL(handle, NavigationStart())
          .WillByDefault(testing::Return(nav_start));
    }
    NavigationHandleTiming timing;
    ON_CALL(handle, GetNavigationHandleTiming())
        .WillByDefault(testing::ReturnRef(timing));
    CreateObserver(&handle);
  }

  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
  BindObserverRemote() {
    mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost> remote;
    DeclarativePerformanceObserver::Bind(main_rfh(),
                                         remote.BindNewPipeAndPassReceiver());
    return remote;
  }

  static void SendNavigationEntry(
      mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>& remote,
      blink::mojom::PerformanceNavigationTimingDataPtr nav,
      bool flush = true) {
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
    entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewNavigation(
        std::move(nav)));
    remote->DidObservePerformanceEntries(std::move(entries));
    if (flush) {
      remote.FlushForTesting();
    }
  }

  void ExpectInvalidNavigationBadMessage(
      blink::mojom::PerformanceNavigationTimingDataPtr bad_data) {
    CreateNavigationObserver(GURL("https://example.com/index.html"));
    mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost> remote =
        BindObserverRemote();
    mojo::test::BadMessageObserver bad_message_observer;
    SendNavigationEntry(remote, std::move(bad_data), /*flush=*/false);
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "DeclarativePerformanceObserver received an invalid navigation "
              "entry.");
  }
  content::TestStoragePartition storage_partition_;
  TestNetworkContext network_context_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(DeclarativePerformanceObserverTest, RecordsVisibilityStateOnCommit) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  EXPECT_EQ(report.type, "performance-observer");
  EXPECT_EQ(report.group, kEndpoint);
  EXPECT_EQ(report.url, kPageURL);

  const base::ListValue* entries = report.body.FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries->size(), 2u);

  const base::Value& entry_val0 = (*entries)[0];
  const base::DictValue* visEntry = entry_val0.GetIfDict();
  ASSERT_TRUE(visEntry);

  const std::string* entryType = visEntry->FindString("entryType");
  ASSERT_TRUE(entryType);
  EXPECT_EQ(*entryType, "visibility-state");

  const std::string* name = visEntry->FindString("name");
  ASSERT_TRUE(name);
  EXPECT_EQ(*name, "visible");

  std::optional<double> startTime = visEntry->FindDouble("startTime");
  ASSERT_TRUE(startTime);
  EXPECT_EQ(*startTime, 0.0);

  std::optional<double> duration = visEntry->FindDouble("duration");
  ASSERT_TRUE(duration);
  EXPECT_EQ(*duration, 0.0);

  // Check session-end entry
  const base::Value& entry_val1 = (*entries)[1];
  const base::DictValue* endEntry = entry_val1.GetIfDict();
  ASSERT_TRUE(endEntry);
  EXPECT_EQ(*(endEntry->FindString("entryType")), "session-end");
  EXPECT_EQ(*(endEntry->FindString("name")), "session-end-event");
}

// Verifies that the first transition to `Visibility::HIDDEN` immediately
// dispatches the single session report and ignores subsequent visibility
// transitions and marks.
TEST_F(DeclarativePerformanceObserverTest, FlushesOnceOnFirstVisibilityHidden) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types = {network::mojom::PerformanceEntryType::kVisibilityState,
                         network::mojom::PerformanceEntryType::kMark};

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);

  auto make_mark = [](const char* name) {
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
    entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewMark(
        blink::mojom::DeclarativePerformanceMark::New(
            name, base::Milliseconds(120), std::nullopt)));
    return entries;
  };

  observer->DidObservePerformanceEntries(make_mark("load_mark"));
  observer->OnVisibilityChanged(Visibility::HIDDEN);

  ASSERT_EQ(network_context_.reports().size(), 1u);
  ASSERT_EQ(network_context_.send_reports_for_source_calls().size(), 1u);

  const base::ListValue* entries =
      network_context_.reports()[0].body.FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries->size(), 4u);
  EXPECT_EQ(*(*entries)[0].GetDict().FindString("name"), "visible");
  EXPECT_EQ(*(*entries)[1].GetDict().FindString("name"), "load_mark");
  EXPECT_EQ(*(*entries)[2].GetDict().FindString("name"), "hidden");
  EXPECT_EQ(*(*entries)[3].GetDict().FindString("entryType"), "session-end");

  observer->OnVisibilityChanged(Visibility::VISIBLE);
  observer->DidObservePerformanceEntries(make_mark("post_hidden_mark"));
  observer->OnVisibilityChanged(Visibility::HIDDEN);
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());
  EXPECT_EQ(network_context_.reports().size(), 1u);
}

TEST_F(DeclarativePerformanceObserverTest, RecordsNavigationTiming) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  base::TimeTicks nav_start = base::TimeTicks::Now();
  ON_CALL(navigation_handle, NavigationStart())
      .WillByDefault(testing::Return(nav_start));

  NavigationHandleTiming timing;
  timing.final_response_start_time = nav_start + base::Milliseconds(500);
  timing.final_request_start_time = nav_start + base::Milliseconds(200);
  timing.final_request_domain_lookup_start_time =
      nav_start + base::Milliseconds(50);
  timing.final_request_domain_lookup_end_time =
      nav_start + base::Milliseconds(100);
  timing.final_request_connect_start_time = nav_start + base::Milliseconds(120);
  timing.final_request_connect_end_time = nav_start + base::Milliseconds(180);
  timing.final_request_ssl_start_time = nav_start + base::Milliseconds(150);

  ON_CALL(navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];

  const base::ListValue* entries = report.body.FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries->size(), 2u);

  const base::Value& entry_val0 = (*entries)[0];
  const base::DictValue* navEntry = entry_val0.GetIfDict();
  ASSERT_TRUE(navEntry);

  // Check session-end entry
  const base::Value& entry_val1 = (*entries)[1];
  const base::DictValue* endEntry = entry_val1.GetIfDict();
  ASSERT_TRUE(endEntry);
  EXPECT_EQ(*(endEntry->FindString("entryType")), "session-end");
  EXPECT_EQ(*(endEntry->FindString("name")), "session-end-event");

  const std::string* entryType = navEntry->FindString("entryType");
  ASSERT_TRUE(entryType);
  EXPECT_EQ(*entryType, "navigation");

  const std::string* name = navEntry->FindString("name");
  ASSERT_TRUE(name);
  EXPECT_EQ(*name, kPageURL.spec());

  std::optional<double> startTime = navEntry->FindDouble("startTime");
  ASSERT_TRUE(startTime);
  EXPECT_EQ(*startTime, 0.0);

  const std::string* deliveryType = navEntry->FindString("deliveryType");
  ASSERT_TRUE(deliveryType);
  EXPECT_EQ(*deliveryType, "");

  std::optional<double> responseStart = navEntry->FindDouble("responseStart");
  ASSERT_TRUE(responseStart);
  EXPECT_EQ(*responseStart, 500.0);

  std::optional<double> requestStart = navEntry->FindDouble("requestStart");
  ASSERT_TRUE(requestStart);
  EXPECT_EQ(*requestStart, 200.0);

  std::optional<double> domainLookupStart =
      navEntry->FindDouble("domainLookupStart");
  ASSERT_TRUE(domainLookupStart);
  EXPECT_EQ(*domainLookupStart, 50.0);

  std::optional<double> domainLookupEnd =
      navEntry->FindDouble("domainLookupEnd");
  ASSERT_TRUE(domainLookupEnd);
  EXPECT_EQ(*domainLookupEnd, 100.0);

  std::optional<double> connectStart = navEntry->FindDouble("connectStart");
  ASSERT_TRUE(connectStart);
  EXPECT_EQ(*connectStart, 120.0);

  std::optional<double> connectEnd = navEntry->FindDouble("connectEnd");
  ASSERT_TRUE(connectEnd);
  EXPECT_EQ(*connectEnd, 180.0);

  std::optional<double> secureConnectionStart =
      navEntry->FindDouble("secureConnectionStart");
  ASSERT_TRUE(secureConnectionStart);
  EXPECT_EQ(*secureConnectionStart, 150.0);
}

TEST_F(DeclarativePerformanceObserverTest, RecordsBFCacheLifecycle) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  NavigationHandleTiming timing;
  ON_CALL(navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  // 1. Commit initial page
  CreateObserver(&navigation_handle);
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);

  // 2. Enter BackForwardCache
  observer->OnEnterBFCache();

  // Buffer should be flushed on entering BFCache
  ASSERT_EQ(network_context_.reports().size(), 1u);
  ASSERT_EQ(network_context_.send_reports_for_source_calls().size(), 1u);
  EXPECT_EQ(network_context_.send_reports_for_source_calls()[0],
            main_rfh()->GetReportingSource());
  const auto& report1 = network_context_.reports()[0];

  const base::ListValue* entries1 = report1.body.FindList("entries");
  ASSERT_TRUE(entries1);
  // initial visible + initial navigation + session-end
  ASSERT_EQ(entries1->size(), 3u);

  const base::Value& nav_entry_val1 = (*entries1)[0];
  const base::DictValue* nav_entry1 = nav_entry_val1.GetIfDict();
  ASSERT_TRUE(nav_entry1);
  EXPECT_EQ(*(nav_entry1->FindString("entryType")), "navigation");
  EXPECT_EQ(*(nav_entry1->FindString("name")), kPageURL.spec());

  const base::Value& vis_entry_val1 = (*entries1)[1];
  const base::DictValue* vis_entry1 = vis_entry_val1.GetIfDict();
  ASSERT_TRUE(vis_entry1);
  EXPECT_EQ(*(vis_entry1->FindString("entryType")), "visibility-state");
  EXPECT_EQ(*(vis_entry1->FindString("name")), "visible");

  const base::Value& end_entry_val = (*entries1)[2];
  const base::DictValue* end_entry = end_entry_val.GetIfDict();
  ASSERT_TRUE(end_entry);
  EXPECT_EQ(*(end_entry->FindString("entryType")), "session-end");
  EXPECT_EQ(*(end_entry->FindString("name")), "session-end-event");

  // Clear reports for testing restore
  network_context_.ClearReports();

  // 3. Restore from BackForwardCache
  MockNavigationHandle restore_handle(kPageURL, main_rfh());
  restore_handle.set_has_committed(true);
  restore_handle.set_is_in_primary_main_frame(true);
  restore_handle.set_is_error_page(false);
  restore_handle.set_is_served_from_bfcache(true);

  observer->OnDidFinishNavigation(&restore_handle);

  // Trigger unload to flush metrics for the RESTORED session
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  ASSERT_EQ(network_context_.send_reports_for_source_calls().size(), 1u);
  EXPECT_EQ(network_context_.send_reports_for_source_calls()[0],
            main_rfh()->GetReportingSource());
  const auto& report2 = network_context_.reports()[0];

  const base::ListValue* entries2 = report2.body.FindList("entries");
  ASSERT_TRUE(entries2);
  // back_forward navigation + initial visible + session-end
  ASSERT_EQ(entries2->size(), 3u);

  const base::Value& end_entry_val2 = (*entries2)[2];
  const base::DictValue* end_entry2 = end_entry_val2.GetIfDict();
  ASSERT_TRUE(end_entry2);
  EXPECT_EQ(*(end_entry2->FindString("entryType")), "session-end");
  EXPECT_EQ(*(end_entry2->FindString("name")), "session-end-event");

  const base::Value& nav_entry_val = (*entries2)[0];
  const base::DictValue* nav_entry = nav_entry_val.GetIfDict();
  ASSERT_TRUE(nav_entry);
  EXPECT_EQ(*(nav_entry->FindString("entryType")), "navigation");
  EXPECT_EQ(*(nav_entry->FindString("type")), "back_forward");
  EXPECT_EQ(*(nav_entry->FindString("name")), kPageURL.spec());

  const base::Value& vis_entry_val = (*entries2)[1];
  const base::DictValue* vis_entry = vis_entry_val.GetIfDict();
  ASSERT_TRUE(vis_entry);
  EXPECT_EQ(*(vis_entry->FindString("entryType")), "visibility-state");
  EXPECT_EQ(*(vis_entry->FindString("name")), "visible");
}

TEST_F(DeclarativePerformanceObserverTest, OnEnterBFCacheNullStoragePartition) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  NavigationHandleTiming timing;
  ON_CALL(navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);

  // Explicitly simulate a null StoragePartition.
  observer->SetStoragePartitionForTesting(nullptr);

  // Entering BFCache should not crash when StoragePartition is null.
  observer->OnEnterBFCache();
  EXPECT_EQ(network_context_.reports().size(), 0u);
  EXPECT_EQ(network_context_.send_reports_for_source_calls().size(), 0u);
}

TEST_F(DeclarativePerformanceObserverTest, RecordsPerformanceMarks) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(network::mojom::PerformanceEntryType::kMark);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Bind Mojo remote
  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  // Simulate receiving performance entries from renderer
  std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;

  // 1. Allowed mark with detail
  base::DictValue detail_dict;
  detail_dict.Set("key", "value");
  auto entry1 = blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "some_mark", base::Milliseconds(100),
          base::Value(std::move(detail_dict))));
  entries.push_back(std::move(entry1));

  observer_remote->DidObservePerformanceEntries(std::move(entries));
  observer_remote.FlushForTesting();

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  EXPECT_EQ(report.type, "performance-observer");
  EXPECT_EQ(report.group, kEndpoint);
  EXPECT_EQ(report.url, kPageURL);

  const base::ListValue* report_entries = report.body.FindList("entries");
  ASSERT_TRUE(report_entries);
  ASSERT_EQ(report_entries->size(), 1u);  // only mark

  const base::Value& entry_val = (*report_entries)[0];
  const base::DictValue* mark_entry = entry_val.GetIfDict();
  ASSERT_TRUE(mark_entry);
  EXPECT_EQ(*(mark_entry->FindString("entryType")), "mark");
  EXPECT_EQ(*(mark_entry->FindString("name")), "some_mark");
  EXPECT_EQ(*(mark_entry->FindDouble("startTime")), 100.0);

  const base::Value* detail = mark_entry->Find("detail");
  ASSERT_TRUE(detail);
  ASSERT_TRUE(detail->is_dict());
  EXPECT_EQ(*(detail->GetDict().FindString("key")), "value");
}

// Verifies that entries whose `TimeDelta` timestamps saturated to
// `TimeDelta::Max()` or `TimeDelta::Min()` (e.g. `performance.mark` with
// `startTime` above `int64_t` max microseconds) are omitted without
// reporting a bad Mojo message, while valid entries in the same batch are
// preserved.
TEST_F(DeclarativePerformanceObserverTest, SkipsEntriesWithSaturatedTimeDelta) {
  const GURL kPageURL("https://example.com/index.html");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = "telemetry";
  policy->entry_types = {
      network::mojom::PerformanceEntryType::kMark,
      network::mojom::PerformanceEntryType::kLargestContentfulPaint};

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));
  CreateObserver(&navigation_handle);

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "saturated_max_mark", base::Milliseconds(1e16), std::nullopt)));
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "saturated_min_mark", base::TimeDelta::Min(), std::nullopt)));
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "valid_mark", base::Milliseconds(120), std::nullopt)));
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
      blink::mojom::DeclarativeLargestContentfulPaint::New(
          base::TimeDelta::Max(), 450, base::Milliseconds(150),
          base::Milliseconds(120), "bad-start", "https://example.com/a.png",
          "IMG")));
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
      blink::mojom::DeclarativeLargestContentfulPaint::New(
          base::Milliseconds(150), 450, base::TimeDelta::Max(),
          base::Milliseconds(120), "bad-render", "https://example.com/b.png",
          "IMG")));
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
      blink::mojom::DeclarativeLargestContentfulPaint::New(
          base::Milliseconds(150), 450, base::Milliseconds(150),
          base::TimeDelta::Min(), "bad-load", "https://example.com/c.png",
          "IMG")));
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
      blink::mojom::DeclarativeLargestContentfulPaint::New(
          base::Milliseconds(150), 450, base::Milliseconds(150),
          base::Milliseconds(120), "valid-hero", "https://example.com/hero.png",
          "IMG")));

  observer_remote->DidObservePerformanceEntries(std::move(entries));
  observer_remote.FlushForTesting();
  EXPECT_FALSE(bad_message_observer.got_bad_message());

  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const base::ListValue* report_entries =
      network_context_.reports()[0].body.FindList("entries");
  ASSERT_TRUE(report_entries);
  ASSERT_EQ(report_entries->size(), 2u);

  const base::DictValue& mark_entry = (*report_entries)[0].GetDict();
  EXPECT_EQ(*mark_entry.FindString("entryType"), "mark");
  EXPECT_EQ(*mark_entry.FindString("name"), "valid_mark");
  EXPECT_EQ(mark_entry.FindDouble("startTime"), 120.0);

  const base::DictValue& lcp_entry = (*report_entries)[1].GetDict();
  EXPECT_EQ(*lcp_entry.FindString("entryType"), "largest-contentful-paint");
  EXPECT_EQ(*lcp_entry.FindString("id"), "valid-hero");
  EXPECT_EQ(lcp_entry.FindDouble("startTime"), 150.0);
}

TEST_F(DeclarativePerformanceObserverTest, RecordsLargestContentfulPaint) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kLargestContentfulPaint);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Bind Mojo remote
  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  // Simulate receiving performance entries from renderer
  // Send first LCP entry
  {
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
    entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
        blink::mojom::DeclarativeLargestContentfulPaint::New(
            base::Milliseconds(150), 450, base::Milliseconds(150),
            base::Milliseconds(120), "hero-img", "https://example.com/hero.png",
            "IMG")));
    observer_remote->DidObservePerformanceEntries(std::move(entries));
    observer_remote.FlushForTesting();
  }

  // Send second larger LCP entry that replaces the first one
  {
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
    entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
        blink::mojom::DeclarativeLargestContentfulPaint::New(
            base::Milliseconds(300), 900, base::Milliseconds(300),
            base::Milliseconds(250), "main-hero",
            "https://example.com/main.png", "DIV")));
    observer_remote->DidObservePerformanceEntries(std::move(entries));
    observer_remote.FlushForTesting();
  }

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  EXPECT_EQ(report.type, "performance-observer");
  EXPECT_EQ(report.group, kEndpoint);
  EXPECT_EQ(report.url, kPageURL);

  const base::ListValue* report_entries = report.body.FindList("entries");
  ASSERT_TRUE(report_entries);
  ASSERT_EQ(report_entries->size(), 2u);

  const base::DictValue* lcp_entry1 = (*report_entries)[0].GetIfDict();
  ASSERT_TRUE(lcp_entry1);
  EXPECT_EQ(*(lcp_entry1->FindString("entryType")), "largest-contentful-paint");
  EXPECT_EQ(*(lcp_entry1->FindDouble("startTime")), 150.0);
  EXPECT_EQ(*(lcp_entry1->FindDouble("size")), 450.0);
  EXPECT_EQ(*(lcp_entry1->FindString("id")), "hero-img");

  const base::DictValue* lcp_entry2 = (*report_entries)[1].GetIfDict();
  ASSERT_TRUE(lcp_entry2);
  EXPECT_EQ(*(lcp_entry2->FindString("entryType")), "largest-contentful-paint");
  EXPECT_EQ(*(lcp_entry2->FindDouble("startTime")), 300.0);
  EXPECT_EQ(*(lcp_entry2->FindDouble("size")), 900.0);
  EXPECT_EQ(*(lcp_entry2->FindString("id")), "main-hero");
}

TEST_F(DeclarativePerformanceObserverTest,
       FiltersPerformanceMarksByIncludeUserTiming) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(network::mojom::PerformanceEntryType::kMark);
  policy->include_user_timing = std::vector<std::string>{"allowed_mark"};

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Bind Mojo remote
  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  // Simulate receiving performance entries from renderer
  std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;

  // 1. Allowed mark
  auto entry1 = blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "allowed_mark", base::Milliseconds(100), std::nullopt));
  entries.push_back(std::move(entry1));

  // 2. Disallowed mark
  auto entry2 = blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "disallowed_mark", base::Milliseconds(200), std::nullopt));
  entries.push_back(std::move(entry2));

  observer_remote->DidObservePerformanceEntries(std::move(entries));
  observer_remote.FlushForTesting();

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  EXPECT_EQ(report.type, "performance-observer");
  EXPECT_EQ(report.group, kEndpoint);
  EXPECT_EQ(report.url, kPageURL);

  const base::ListValue* report_entries = report.body.FindList("entries");
  ASSERT_TRUE(report_entries);
  ASSERT_EQ(report_entries->size(), 1u);  // only allowed_mark

  const base::Value& entry_val = (*report_entries)[0];
  const base::DictValue* mark_entry = entry_val.GetIfDict();
  ASSERT_TRUE(mark_entry);
  EXPECT_EQ(*(mark_entry->FindString("entryType")), "mark");
  EXPECT_EQ(*(mark_entry->FindString("name")), "allowed_mark");
  EXPECT_EQ(*(mark_entry->FindDouble("startTime")), 100.0);
}

TEST_F(DeclarativePerformanceObserverTest, RecordsPrerenderActivation) {
  const GURL kPageURL("https://example.com/prerender.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);

  MockNavigationHandle initial_navigation_handle(kPageURL, main_rfh());
  initial_navigation_handle.set_has_committed(true);
  ON_CALL(initial_navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  base::TimeTicks nav_start = base::TimeTicks::Now();
  ON_CALL(initial_navigation_handle, NavigationStart())
      .WillByDefault(testing::Return(nav_start));

  NavigationHandleTiming timing;
  ON_CALL(initial_navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));

  CreateObserver(&initial_navigation_handle);

  // Simulate prerender activation
  MockNavigationHandle activation_navigation_handle(kPageURL, main_rfh());
  activation_navigation_handle.set_has_committed(true);
  activation_navigation_handle.set_is_prerendered_page_activation(true);

  base::TimeTicks activation_start = nav_start + base::Milliseconds(123);
  ON_CALL(activation_navigation_handle, NavigationStart())
      .WillByDefault(testing::Return(activation_start));

  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);
  observer->OnPrerenderActivation(&activation_navigation_handle);

  // Trigger flush
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  EXPECT_EQ(report.type, "performance-observer");
  EXPECT_EQ(report.group, kEndpoint);

  const base::ListValue* report_entries = report.body.FindList("entries");
  ASSERT_TRUE(report_entries);
  ASSERT_EQ(report_entries->size(), 2u);  // navigation, session-end

  const base::Value& nav_val = (*report_entries)[0];
  const base::DictValue* nav_entry = nav_val.GetIfDict();
  ASSERT_TRUE(nav_entry);
  EXPECT_EQ(nav_entry->FindStr("entryType"), "navigation");
  EXPECT_EQ(nav_entry->FindStr("deliveryType"), "");
  EXPECT_EQ(*(nav_entry->FindDouble("activationStart")), 123.0);
}

class DeclarativePerformanceObserverPrerenderTest
    : public DeclarativePerformanceObserverTest {
 protected:
  // Stores one early failure report for `url`'s origin, then starts and commits
  // a prerender for `url`. Returns the prerendered main frame.
  RenderFrameHost* SeedEarlyFailureAndCommitPrerender(const GURL& url) {
    const url::Origin origin = url::Origin::Create(url);
    auto* partition =
        static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
    auto* store = partition->GetDeclarativePerformanceObserverStore();
    store->SetEarlyFailurePolicy(origin, true);

    NavigationHandleTiming failure_timing;
    testing::NiceMock<MockNavigationHandle> failed_handle(url, main_rfh());
    ON_CALL(failed_handle, GetNavigationHandleTiming())
        .WillByDefault(testing::ReturnRef(failure_timing));
    DeclarativePerformanceObserver::RecordEarlyNavigationFailure(&failed_handle,
                                                                 partition);
    FlushStore(store, origin);

    return WebContentsTester::For(web_contents())
        ->AddPrerenderAndCommitNavigation(url);
  }

  // Attaches an observer opted in to early failure capture to `rfh`, as the
  // commit of `url` in a prerendered main frame would.
  void CreatePrerenderObserver(RenderFrameHost* rfh, const GURL& url) {
    auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
    policy->reporting_endpoint = "telemetry";
    policy->capture_early_failures = true;
    policy->entry_types.push_back(
        network::mojom::PerformanceEntryType::kNavigation);

    NavigationHandleTiming timing;
    testing::NiceMock<MockNavigationHandle> navigation_handle(url, rfh);
    navigation_handle.set_has_committed(true);
    ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
        .WillByDefault(testing::Return(policy.get()));
    ON_CALL(navigation_handle, GetNavigationHandleTiming())
        .WillByDefault(testing::ReturnRef(timing));
    ON_CALL(navigation_handle, IsInPrerenderedMainFrame())
        .WillByDefault(testing::Return(true));
    CreateObserverFor(rfh, &navigation_handle);
  }

 private:
  test::ScopedPrerenderFeatureList prerender_feature_list_;
};

TEST_F(DeclarativePerformanceObserverPrerenderTest,
       SkipsReportForDiscardedPrerender) {
  const GURL kInitialURL("https://example.com/index.html");
  const GURL kPrerenderURL("https://example.com/prerender.html");

  test::ScopedPrerenderWebContentsDelegate delegate(*web_contents());
  WebContentsTester::For(web_contents())->NavigateAndCommit(kInitialURL);

  RenderFrameHost* prerender_rfh =
      WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(kPrerenderURL);
  ASSERT_TRUE(prerender_rfh);
  ASSERT_EQ(prerender_rfh->GetLifecycleState(),
            RenderFrameHost::LifecycleState::kPrerendering);

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = "telemetry";
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);

  MockNavigationHandle navigation_handle(kPrerenderURL, prerender_rfh);
  navigation_handle.set_has_committed(true);
  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));
  NavigationHandleTiming timing;
  ON_CALL(navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));
  CreateObserverFor(prerender_rfh, &navigation_handle);

  auto* registry =
      static_cast<WebContentsImpl*>(web_contents())->GetPrerenderHostRegistry();
  PrerenderHost* host = registry->FindHostByUrlForTesting(kPrerenderURL);
  ASSERT_TRUE(host);
  // PrerenderHostRegistry erases the host from its map synchronously but
  // destroys the PrerenderHost, and with it the RenderFrameHost, on a later
  // task. The flush under test runs from RenderFrameDeleted, so wait for that
  // rather than for the registry lookup to start failing.
  RenderFrameDeletedObserver deleted_observer(prerender_rfh);
  registry->CancelHost(host->prerender_host_id(),
                       PrerenderFinalStatus::kDestroyed);
  ASSERT_TRUE(deleted_observer.WaitUntilDeleted());

  EXPECT_TRUE(network_context_.reports().empty());
}

TEST_F(DeclarativePerformanceObserverPrerenderTest,
       DoesNotDrainEarlyFailureStoreWhilePrerendering) {
  const GURL kInitialURL("https://example.com/index.html");
  const GURL kPrerenderURL("https://example.com/prerender.html");

  test::ScopedPrerenderWebContentsDelegate delegate(*web_contents());
  WebContentsTester::For(web_contents())->NavigateAndCommit(kInitialURL);

  RenderFrameHost* prerender_rfh =
      SeedEarlyFailureAndCommitPrerender(kPrerenderURL);
  ASSERT_TRUE(prerender_rfh);
  ASSERT_EQ(prerender_rfh->GetLifecycleState(),
            RenderFrameHost::LifecycleState::kPrerendering);

  CreatePrerenderObserver(prerender_rfh, kPrerenderURL);

  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  FlushStore(partition->GetDeclarativePerformanceObserverStore(),
             url::Origin::Create(kPrerenderURL));

  EXPECT_TRUE(network_context_.reports().empty());
}

TEST_F(DeclarativePerformanceObserverPrerenderTest,
       SendsDeferredEarlyFailureReportsOnPrerenderActivation) {
  const GURL kInitialURL("https://example.com/index.html");
  const GURL kPrerenderURL("https://example.com/prerender.html");
  const url::Origin kPrerenderOrigin = url::Origin::Create(kPrerenderURL);

  test::ScopedPrerenderWebContentsDelegate delegate(*web_contents());
  WebContentsTester::For(web_contents())->NavigateAndCommit(kInitialURL);

  RenderFrameHost* prerender_rfh =
      SeedEarlyFailureAndCommitPrerender(kPrerenderURL);
  ASSERT_TRUE(prerender_rfh);
  CreatePrerenderObserver(prerender_rfh, kPrerenderURL);

  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  auto* store = partition->GetDeclarativePerformanceObserverStore();

  // Precondition: the stored report is still deferred at this point. Without
  // it the assertion below would hold even if nothing happened on activation.
  FlushStore(store, kPrerenderOrigin);
  ASSERT_TRUE(network_context_.reports().empty());

  WebContentsTester::For(web_contents())
      ->ActivatePrerenderedPage(kPrerenderURL);

  FlushStore(store, kPrerenderOrigin);

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const base::ListValue* entries =
      network_context_.reports()[0].body.FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries->size(), 1u);
  const base::DictValue* entry = (*entries)[0].GetIfDict();
  ASSERT_TRUE(entry);
  EXPECT_EQ(*(entry->FindString("entryType")), "navigation");
  EXPECT_EQ(*(entry->FindString("name")), kPrerenderOrigin.GetURL().spec());
  EXPECT_EQ(entry->Find("error"), nullptr);
}

TEST_F(DeclarativePerformanceObserverTest,
       RecordsEarlyFailureAsSeparateReportOnOptIn) {
  const GURL kPageURL("https://example.com/index.html");
  const url::Origin kOrigin = url::Origin::Create(kPageURL);
  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  ASSERT_TRUE(partition);

  partition->GetDeclarativePerformanceObserverStore()->SetEarlyFailurePolicy(
      kOrigin, true);

  NavigationHandleTiming default_timing;
  testing::NiceMock<MockNavigationHandle> failed_handle(kPageURL, main_rfh());
  ON_CALL(failed_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(default_timing));
  DeclarativePerformanceObserver::RecordEarlyNavigationFailure(&failed_handle,
                                                               partition);

  base::RunLoop barrier;
  partition->GetDeclarativePerformanceObserverStore()->SetEarlyFailurePolicy(
      kOrigin, true, barrier.QuitClosure());
  barrier.Run();

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = "telemetry";
  policy->capture_early_failures = true;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  base::RunLoop sync_loop;
  partition->GetDeclarativePerformanceObserverStore()->SetEarlyFailurePolicy(
      kOrigin, true, sync_loop.QuitClosure());
  sync_loop.Run();

  // The early failure report must be queued and immediately flushed via
  // `SendReportsForSource()` using the document's `reporting_source_` as soon
  // as it is taken from the store, before the session ends.
  ASSERT_EQ(network_context_.reports().size(), 1u);
  ASSERT_EQ(network_context_.send_reports_for_source_calls().size(), 1u);
  EXPECT_EQ(network_context_.send_reports_for_source_calls()[0],
            main_rfh()->GetReportingSource());

  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 2u);
  ASSERT_EQ(network_context_.send_reports_for_source_calls().size(), 2u);
  EXPECT_EQ(network_context_.send_reports_for_source_calls()[1],
            main_rfh()->GetReportingSource());

  // First report: Early failure navigation timing
  const auto& failure_report = network_context_.reports()[0];
  EXPECT_EQ(failure_report.url, kOrigin.GetURL());
  EXPECT_EQ(failure_report.reporting_source, main_rfh()->GetReportingSource());
  const base::ListValue* failure_entries =
      failure_report.body.FindList("entries");
  ASSERT_TRUE(failure_entries);
  ASSERT_EQ(failure_entries->size(), 1u);
  const base::Value& failure_entry_val = (*failure_entries)[0];
  const base::DictValue* failure_nav_entry = failure_entry_val.GetIfDict();
  ASSERT_TRUE(failure_nav_entry);
  EXPECT_EQ(*(failure_nav_entry->FindString("entryType")), "navigation");
  EXPECT_EQ(*(failure_nav_entry->FindString("name")), kOrigin.GetURL().spec());
  EXPECT_EQ(failure_nav_entry->Find("error"), nullptr);

  // Second report: Main document session timing (visibility-state and
  // session-end)
  const auto& main_report = network_context_.reports()[1];
  EXPECT_EQ(main_report.url, kPageURL);
  EXPECT_EQ(main_report.reporting_source, main_rfh()->GetReportingSource());
  const base::ListValue* main_entries = main_report.body.FindList("entries");
  ASSERT_TRUE(main_entries);
  ASSERT_EQ(main_entries->size(), 2u);
}

// Verifies that pre-header early failure entries omit the non-standard `error`
// key and leave DNS/connect/SSL milestones at 0 even if
// `NavigationHandleTiming` holds timestamps (for example from a prior redirect
// hop).
TEST_F(DeclarativePerformanceObserverTest,
       RecordsEarlyFailureWithZeroNetworkTimingsAndNoErrorKey) {
  const GURL kPageURL("https://example.com/path?q=1");
  const url::Origin kOrigin = url::Origin::Create(kPageURL);
  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  ASSERT_TRUE(partition);
  auto* store = partition->GetDeclarativePerformanceObserverStore();
  store->SetEarlyFailurePolicy(kOrigin, true);

  const base::TimeTicks nav_start =
      base::TimeTicks::Now() - base::Milliseconds(100);

  // Populate complete DNS/connect/SSL timings on the handle to confirm
  // `RecordEarlyNavigationFailure` ignores them rather than reporting a prior
  // hop's timings for a failed request.
  NavigationHandleTiming prior_hop_timing;
  prior_hop_timing.first_request_domain_lookup_start_time =
      nav_start + base::Milliseconds(1);
  prior_hop_timing.first_request_domain_lookup_end_time =
      nav_start + base::Milliseconds(2);
  prior_hop_timing.final_request_domain_lookup_start_time =
      nav_start + base::Milliseconds(10);
  prior_hop_timing.final_request_domain_lookup_end_time =
      nav_start + base::Milliseconds(25);
  prior_hop_timing.final_request_connect_start_time =
      nav_start + base::Milliseconds(30);
  prior_hop_timing.final_request_connect_end_time =
      nav_start + base::Milliseconds(40);
  prior_hop_timing.final_request_ssl_start_time =
      nav_start + base::Milliseconds(35);

  testing::NiceMock<MockNavigationHandle> handle(kPageURL, main_rfh());
  ON_CALL(handle, NavigationStart()).WillByDefault(testing::Return(nav_start));
  ON_CALL(handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(prior_hop_timing));
  DeclarativePerformanceObserver::RecordEarlyNavigationFailure(&handle,
                                                               partition);

  FlushStore(store, kOrigin);

  base::ListValue reports;
  base::RunLoop take_loop;
  store->TakeEarlyFailureReports(
      kOrigin, base::BindOnce(
                   [](base::ListValue* out, base::OnceClosure quit,
                      base::ListValue res) {
                     *out = std::move(res);
                     std::move(quit).Run();
                   },
                   &reports, take_loop.QuitClosure()));
  take_loop.Run();

  ASSERT_EQ(reports.size(), 1u);

  const base::DictValue* entry = reports[0].GetIfDict();
  ASSERT_TRUE(entry);
  EXPECT_EQ(*(entry->FindString("name")), kOrigin.GetURL().spec());
  EXPECT_EQ(*(entry->FindString("entryType")), "navigation");
  EXPECT_EQ(entry->Find("error"), nullptr);
  EXPECT_GE(*(entry->FindDouble("duration")), 100.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("requestStart")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("responseStart")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("domainLookupStart")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("domainLookupEnd")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("connectStart")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("connectEnd")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("secureConnectionStart")), 0.0);
  EXPECT_DOUBLE_EQ(*(entry->FindDouble("activationStart")), 0.0);
}

TEST_F(DeclarativePerformanceObserverTest, Enforces640KBFIFOQuota) {
  const GURL kPageURL("https://example.com/index.html");
  const url::Origin kOrigin = url::Origin::Create(kPageURL);
  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());

  base::RunLoop run_loop_limit;
  partition->GetDeclarativePerformanceObserverStore()->SetQuotaLimitForTesting(
      4096, run_loop_limit.QuitClosure());
  run_loop_limit.Run();

  base::RunLoop run_loop1;
  partition->GetDeclarativePerformanceObserverStore()->SetEarlyFailurePolicy(
      kOrigin, true, run_loop1.QuitClosure());
  run_loop1.Run();

  NavigationHandleTiming default_timing;
  testing::NiceMock<MockNavigationHandle> sample_handle(kPageURL, main_rfh());
  ON_CALL(sample_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(default_timing));
  for (int i = 0; i < 20; ++i) {
    DeclarativePerformanceObserver::RecordEarlyNavigationFailure(&sample_handle,
                                                                 partition);
  }

  base::RunLoop barrier;
  partition->GetDeclarativePerformanceObserverStore()->SetEarlyFailurePolicy(
      kOrigin, true, barrier.QuitClosure());
  barrier.Run();

  base::ListValue reports;
  base::RunLoop run_loop2;
  partition->GetDeclarativePerformanceObserverStore()->TakeEarlyFailureReports(
      kOrigin, base::BindOnce(
                   [](base::ListValue* out, base::OnceClosure quit,
                      base::ListValue res) {
                     *out = std::move(res);
                     std::move(quit).Run();
                   },
                   &reports, run_loop2.QuitClosure()));
  run_loop2.Run();
  // The 4096-byte quota must retain recent entries without exceeding the cap
  // while evicting older entries from the 20 recorded failures.
  EXPECT_GT(reports.size(), 0u);
  EXPECT_LT(reports.size(), 20u);
  size_t total_bytes = 0;
  for (const base::Value& report : reports) {
    std::optional<std::string> json = base::WriteJson(report);
    ASSERT_TRUE(json.has_value());
    total_bytes += json->size();
  }
  EXPECT_LE(total_bytes, 4096u);
}

TEST_F(DeclarativePerformanceObserverTest,
       RecordsEarlyFailureInCorrectPartition) {
  const GURL kCustomSite("https://custom-example.com");
  const GURL kCustomURL("https://custom-example.com/index.html");
  const url::Origin kCustomOrigin = url::Origin::Create(kCustomURL);

  // 1. Set up the custom storage partition client.
  CustomStoragePartitionForSomeSites client(kCustomSite);
  ScopedContentBrowserClientSetting setting(&client);

  auto* default_partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());

  auto* browser_context = main_rfh()->GetBrowserContext();
  StoragePartitionConfig config =
      client.GetStoragePartitionConfigForSite(browser_context, kCustomSite);
  auto* custom_partition = static_cast<StoragePartitionImpl*>(
      browser_context->GetStoragePartition(config));

  ASSERT_NE(default_partition, custom_partition);

  // 2. Set early failure policy in the CUSTOM partition and default partition.
  base::RunLoop barrier1;
  custom_partition->GetDeclarativePerformanceObserverStore()
      ->SetEarlyFailurePolicy(kCustomOrigin, true, barrier1.QuitClosure());
  barrier1.Run();

  base::RunLoop barrier2;
  default_partition->GetDeclarativePerformanceObserverStore()
      ->SetEarlyFailurePolicy(kCustomOrigin, false, barrier2.QuitClosure());
  barrier2.Run();

  // 3. Simulate failure.
  std::unique_ptr<NavigationSimulator> failed_simulator =
      NavigationSimulator::CreateBrowserInitiated(kCustomURL, web_contents());
  failed_simulator->Start();
  failed_simulator->Fail(net::ERR_CONNECTION_REFUSED);

  // Sync database operations.
  base::RunLoop sync_loop;
  custom_partition->GetDeclarativePerformanceObserverStore()
      ->SetEarlyFailurePolicy(kCustomOrigin, true, sync_loop.QuitClosure());
  sync_loop.Run();

  // 4. Verify report is in the CUSTOM partition's store.
  base::ListValue custom_reports;
  base::RunLoop run_loop1;
  custom_partition->GetDeclarativePerformanceObserverStore()
      ->TakeEarlyFailureReports(
          kCustomOrigin, base::BindOnce(
                             [](base::ListValue* out, base::OnceClosure quit,
                                base::ListValue res) {
                               *out = std::move(res);
                               std::move(quit).Run();
                             },
                             &custom_reports, run_loop1.QuitClosure()));
  run_loop1.Run();
  EXPECT_EQ(custom_reports.size(), 1u);

  // 5. Verify report is NOT in the DEFAULT partition's store.
  base::ListValue default_reports;
  base::RunLoop run_loop2;
  default_partition->GetDeclarativePerformanceObserverStore()
      ->TakeEarlyFailureReports(
          kCustomOrigin, base::BindOnce(
                             [](base::ListValue* out, base::OnceClosure quit,
                                base::ListValue res) {
                               *out = std::move(res);
                               std::move(quit).Run();
                             },
                             &default_reports, run_loop2.QuitClosure()));
  run_loop2.Run();
  EXPECT_EQ(default_reports.size(), 0u);
}

class DeclarativePerformanceObserverOriginTrialTest
    : public DeclarativePerformanceObserverTest {
 public:
  DeclarativePerformanceObserverOriginTrialTest() = default;

 private:
  blink::ScopedTestOriginTrialPolicy origin_trial_policy_;
};

TEST_F(DeclarativePerformanceObserverOriginTrialTest, OriginTrialGated) {
  const GURL kPageURL("https://example.com/index.html");

  // 1. Reset explicit override to test default Origin Trial gated behavior.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  // 2. Try to navigate WITH the Performance-Observer header but WITHOUT the OT
  // token.
  {
    auto simulator =
        NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
    simulator->Start();

    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Performance-Observer",
                       "report-to=\"telemetry\", capture-early-failures=true, "
                       "entry-types=(\"navigation\")");
    simulator->SetResponseHeaders(headers);
    simulator->Commit();

    // Verify that the observer was NOT created (because OT is missing).
    auto* observer =
        DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
    EXPECT_FALSE(observer);
  }

  // 2b. Try to navigate WITH the Performance-Observer header AND WITH a token
  // for a DIFFERENT feature.
  {
    auto simulator =
        NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
    simulator->Start();

    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Performance-Observer",
                       "report-to=\"telemetry\", capture-early-failures=true, "
                       "entry-types=(\"navigation\")");
    // Valid token for https://example.com but for "DummyFeature"
    headers->AddHeader(
        "Origin-Trial",
        "A/UfT0vT/si9yD1YdLXncUei180zQQrpu8+QaF/yhQgfBhERC0jdyFswSttoojUXStecZ"
        "0xCwL3gRiYCxsf+AwAAAABWeyJvcmlnaW4iOiAiaHR0cHM6Ly9leGFtcGxlLmNvbTo0ND"
        "MiLCAiZmVhdHVyZSI6ICJIdW1teUZlYXR1cmUiLCAiZXhwaXJ5IjogMjAwMDAwMDAwMH0"
        "=");
    simulator->SetResponseHeaders(headers);
    simulator->Commit();

    // Verify that the observer was NOT created (because the token is for a
    // different feature).
    auto* observer =
        DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
    EXPECT_FALSE(observer);
  }

  // 2c. Try to navigate WITH the Performance-Observer header AND WITH a
  // MALFORMED token.
  {
    auto simulator =
        NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
    simulator->Start();

    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Performance-Observer",
                       "report-to=\"telemetry\", capture-early-failures=true, "
                       "entry-types=(\"navigation\")");
    // Malformed token
    headers->AddHeader("Origin-Trial", "not-a-valid-token-at-all");
    simulator->SetResponseHeaders(headers);
    simulator->Commit();

    // Verify that the observer was NOT created.
    auto* observer =
        DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
    EXPECT_FALSE(observer);
  }

  // 3. Try to navigate WITH the Performance-Observer header AND WITH a VALID OT
  // token.
  {
    auto simulator =
        NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
    simulator->Start();

    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Performance-Observer",
                       "report-to=\"telemetry\", capture-early-failures=true, "
                       "entry-types=(\"navigation\")");
    // Valid token for https://example.com and DeclarativePerformanceObserver
    headers->AddHeader(
        "Origin-Trial",
        "A6umeji0ZeijjMlMf+9BwGsWirfa1RScCpY7xKTExl1kdyzXKLwnYfdCIgFv4FoVaBDUzX"
        "z15kxM/25jT7kN/gwAAABoeyJvcmlnaW4iOiAiaHR0cHM6Ly9leGFtcGxlLmNvbTo0NDM"
        "iLCAiZmVhdHVyZSI6ICJEZWNsYXJhdGl2ZVBlcmZvcm1hbmNlT2JzZXJ2ZXIiLCAiZXhw"
        "aXJ5IjogMjAwMDAwMDAwMH0=");

    simulator->SetResponseHeaders(headers);
    simulator->Commit();

    // Verify that the observer WAS successfully created!
    auto* observer =
        DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
    EXPECT_TRUE(observer);
  }
}

TEST_F(DeclarativePerformanceObserverOriginTrialTest, KillSwitchGated) {
  const GURL kPageURL("https://example.com/index.html");

  // Disable via killswitch.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kDeclarativePerformanceObserver);

  auto simulator =
      NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
  simulator->Start();

  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  headers->AddHeader("Performance-Observer",
                     "report-to=\"telemetry\", capture-early-failures=true, "
                     "entry-types=(\"navigation\")");
  // Valid token for https://example.com and DeclarativePerformanceObserver
  headers->AddHeader(
      "Origin-Trial",
      "A6umeji0ZeijjMlMf+9BwGsWirfa1RScCpY7xKTExl1kdyzXKLwnYfdCIgFv4FoVaBDUzX"
      "z15kxM/25jT7kN/gwAAABoeyJvcmlnaW4iOiAiaHR0cHM6Ly9leGFtcGxlLmNvbTo0NDM"
      "iLCAiZmVhdHVyZSI6ICJEZWNsYXJhdGl2ZVBlcmZvcm1hbmNlT2JzZXJ2ZXIiLCAiZXhw"
      "aXJ5IjogMjAwMDAwMDAwMH0=");

  simulator->SetResponseHeaders(headers);
  simulator->Commit();

  // Verify that even with a valid OT token, the observer is NOT created when
  // killswitch is active.
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  EXPECT_FALSE(observer);
}

TEST_F(DeclarativePerformanceObserverOriginTrialTest,
       ExplicitFlagOverrideEnablesWithoutOriginTrial) {
  const GURL kPageURL("https://example.com/index.html");

  // Enable explicitly via commandline/Finch override
  // (`override_state.has_value() && override_state.value()`).
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kDeclarativePerformanceObserver);

  auto simulator =
      NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
  simulator->Start();

  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  headers->AddHeader("Performance-Observer",
                     "report-to=\"telemetry\", capture-early-failures=true, "
                     "entry-types=(\"navigation\")");
  // NOTICE: No Origin-Trial token header is added.
  simulator->SetResponseHeaders(headers);
  simulator->Commit();

  // Verify that explicitly overriding the flag enables the feature and
  // GetDeclarativePerformanceObserverPolicy() activates the observer even
  // without a valid Origin Trial token.
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  EXPECT_TRUE(observer);
}

TEST_F(DeclarativePerformanceObserverOriginTrialTest,
       EarlyFailuresParamDisabledPreventsPolicyRegistration) {
  const GURL kPageURL("https://example.com/index.html");

  // Enable kDeclarativePerformanceObserver but disable
  // kDeclarativePerformanceObserverCaptureEarlyFailures param.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kDeclarativePerformanceObserver,
      {{"DeclarativePerformanceObserverSupportCaptureEarlyFailures", "false"}});

  // 1. Navigate with the Performance-Observer header containing
  // capture-early-failures=true, and a valid Origin-Trial token.
  auto simulator =
      NavigationSimulator::CreateBrowserInitiated(kPageURL, web_contents());
  simulator->Start();

  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  headers->AddHeader("Performance-Observer",
                     "report-to=\"telemetry\", capture-early-failures=true, "
                     "entry-types=(\"navigation\")");
  headers->AddHeader(
      "Origin-Trial",
      "A6umeji0ZeijjMlMf+9BwGsWirfa1RScCpY7xKTExl1kdyzXKLwnYfdCIgFv4FoVaBDUzX"
      "z15kxM/25jT7kN/gwAAABoeyJvcmlnaW4iOiAiaHR0cHM6Ly9leGFtcGxlLmNvbTo0NDM"
      "iLCAiZmVhdHVyZSI6ICJEZWNsYXJhdGl2ZVBlcmZvcm1hbmNlT2JzZXJ2ZXIiLCAiZXhw"
      "aXJ5IjogMjAwMDAwMDAwMH0=");

  simulator->SetResponseHeaders(headers);
  simulator->Commit();

  // 2. Verify DPO observer is created.
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  EXPECT_TRUE(observer);

  // 3. Since the database did not register a true early failure policy,
  // early failures should NOT be recorded.
  auto* partition = main_rfh()->GetStoragePartition();
  auto* partition_impl = static_cast<StoragePartitionImpl*>(partition);
  auto* store = partition_impl->GetDeclarativePerformanceObserverStore();
  ASSERT_TRUE(store);

  // Wait for database tasks to finish to be sure.
  base::RunLoop run_loop;
  store->SetEarlyFailurePolicy(url::Origin::Create(kPageURL), false,
                               run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_FALSE(store->HasEarlyFailurePolicy(url::Origin::Create(kPageURL)));
}

TEST_F(DeclarativePerformanceObserverTest,
       EarlyFailuresParamDisabledPreventsRecordingEvenIfPreviouslyOptedIn) {
  const GURL kPageURL("https://example.com/index.html");
  const url::Origin kOrigin = url::Origin::Create(kPageURL);
  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  ASSERT_TRUE(partition);

  // Disable kDeclarativePerformanceObserverCaptureEarlyFailures param.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kDeclarativePerformanceObserver,
      {{"DeclarativePerformanceObserverSupportCaptureEarlyFailures", "false"}});

  // Force opt-in to simulate previous registration.
  partition->GetDeclarativePerformanceObserverStore()->SetEarlyFailurePolicy(
      kOrigin, true);

  NavigationHandleTiming default_timing;
  testing::NiceMock<MockNavigationHandle> failed_handle(kPageURL, main_rfh());
  ON_CALL(failed_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(default_timing));

  // Try to record early failure.
  DeclarativePerformanceObserver::RecordEarlyNavigationFailure(&failed_handle,
                                                               partition);

  // Take reports to verify no reports were saved.
  base::RunLoop run_loop;
  base::ListValue reports;
  partition->GetDeclarativePerformanceObserverStore()->TakeEarlyFailureReports(
      kOrigin,
      base::BindOnce(
          [](base::RunLoop* loop, base::ListValue* out, base::ListValue list) {
            *out = std::move(list);
            loop->Quit();
          },
          &run_loop, &reports));
  run_loop.Run();

  EXPECT_EQ(reports.size(), 0u);
}

TEST_F(DeclarativePerformanceObserverTest, DocumentBufferLimitEnforced) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(network::mojom::PerformanceEntryType::kMark);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Bind Mojo remote
  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  // 1. Send first entry just under 640KB limit (e.g. 400KB detail string)
  {
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
    base::DictValue detail_dict;
    detail_dict.Set("payload", std::string(400 * 1024, 'a'));
    auto entry = blink::mojom::DeclarativePerformanceEntry::NewMark(
        blink::mojom::DeclarativePerformanceMark::New(
            "mark_1", base::Milliseconds(100),
            base::Value(std::move(detail_dict))));
    entries.push_back(std::move(entry));

    observer_remote->DidObservePerformanceEntries(std::move(entries));
    observer_remote.FlushForTesting();
  }

  // 2. Send second entry (e.g. 300KB detail string) which pushes total above
  // 640KB
  {
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
    base::DictValue detail_dict;
    detail_dict.Set("payload", std::string(300 * 1024, 'b'));
    auto entry = blink::mojom::DeclarativePerformanceEntry::NewMark(
        blink::mojom::DeclarativePerformanceMark::New(
            "mark_2", base::Milliseconds(200),
            base::Value(std::move(detail_dict))));
    entries.push_back(std::move(entry));

    observer_remote->DidObservePerformanceEntries(std::move(entries));
    observer_remote.FlushForTesting();
  }

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  // Verify that only the first report was sent and the second was dropped
  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  const base::ListValue* entries_list = report.body.FindList("entries");
  ASSERT_TRUE(entries_list);

  // We expect only mark_1 to be present. mark_2 should be dropped.
  EXPECT_EQ(entries_list->size(), 1u);
  bool found_mark_1 = false;
  bool found_mark_2 = false;
  for (const auto& entry : *entries_list) {
    if (const base::DictValue* dict = entry.GetIfDict()) {
      if (const std::string* name = dict->FindString("name")) {
        if (*name == "mark_1") {
          found_mark_1 = true;
        }
        if (*name == "mark_2") {
          found_mark_2 = true;
        }
      }
    }
  }
  EXPECT_TRUE(found_mark_1);
  EXPECT_FALSE(found_mark_2);
}

TEST_F(DeclarativePerformanceObserverTest,
       DocumentBufferEntryCountLimitEnforced) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(network::mojom::PerformanceEntryType::kMark);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  // Bind Mojo remote
  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  // Set the limit to 5 for testing
  DeclarativePerformanceObserver* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);
  observer->SetMaxBufferedEntriesForTesting(5);

  // Send 6 tiny performance entries.
  // The first 5 should be buffered successfully, and the 6th should be dropped.
  std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
  for (int i = 0; i < 6; ++i) {
    auto entry = blink::mojom::DeclarativePerformanceEntry::NewMark(
        blink::mojom::DeclarativePerformanceMark::New(
            "mark_tiny", base::Milliseconds(i), std::nullopt));
    entries.push_back(std::move(entry));
  }
  observer_remote->DidObservePerformanceEntries(std::move(entries));
  observer_remote.FlushForTesting();

  // Trigger unload to flush metrics
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  // Verify that reports are generated and the entry count is capped exactly
  // at 5.
  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];
  const base::ListValue* entries_list = report.body.FindList("entries");
  ASSERT_TRUE(entries_list);

  EXPECT_EQ(entries_list->size(), 5u);
}

TEST_F(DeclarativePerformanceObserverTest, RecordsUseCounter) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  MockDPOContentBrowserClient mock_client;
  ContentBrowserClient* old_client = SetBrowserClientForTesting(&mock_client);

  EXPECT_CALL(mock_client,
              LogWebFeatureForCurrentPage(
                  main_rfh(),
                  blink::mojom::WebFeature::kDeclarativePerformanceObserver))
      .Times(1);

  CreateObserver(&navigation_handle);

  SetBrowserClientForTesting(old_client);
}

TEST_F(DeclarativePerformanceObserverTest,
       SanitizesReportUrlsInNavigationEntry) {
  const GURL kPageURL("https://user:password@example.com/index.html#section1");
  const GURL kExpectedSanitizedURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  NavigationHandleTiming timing;
  ON_CALL(navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);

  observer->OnEnterBFCache();

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report1 = network_context_.reports()[0];
  EXPECT_EQ(report1.type, "performance-observer");

  const base::ListValue* entries1 = report1.body.FindList("entries");
  ASSERT_TRUE(entries1);
  ASSERT_GE(entries1->size(), 1u);

  const base::DictValue* nav_entry1 = (*entries1)[0].GetIfDict();
  ASSERT_TRUE(nav_entry1);
  EXPECT_EQ(*(nav_entry1->FindString("entryType")), "navigation");
  EXPECT_EQ(*(nav_entry1->FindString("name")), kExpectedSanitizedURL.spec());

  network_context_.ClearReports();

  const GURL kBFCacheURL(
      "https://user:password@example.com/index.html#section2");
  MockNavigationHandle restore_handle(kBFCacheURL, main_rfh());
  restore_handle.set_has_committed(true);
  restore_handle.set_is_in_primary_main_frame(true);
  restore_handle.set_is_error_page(false);
  restore_handle.set_is_served_from_bfcache(true);

  observer->OnDidFinishNavigation(&restore_handle);

  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report2 = network_context_.reports()[0];
  const base::ListValue* entries2 = report2.body.FindList("entries");
  ASSERT_TRUE(entries2);
  ASSERT_GE(entries2->size(), 1u);

  const base::DictValue* nav_entry2 = (*entries2)[0].GetIfDict();
  ASSERT_TRUE(nav_entry2);
  EXPECT_EQ(*(nav_entry2->FindString("entryType")), "navigation");
  EXPECT_EQ(*(nav_entry2->FindString("type")), "back_forward");
  EXPECT_EQ(*(nav_entry2->FindString("name")), kExpectedSanitizedURL.spec());
}

TEST_F(DeclarativePerformanceObserverTest, SanitizesReportUrlsInLcpEntry) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kLargestContentfulPaint);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  NavigationHandleTiming timing;
  ON_CALL(navigation_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&navigation_handle);

  mojo::Remote<blink::mojom::DeclarativePerformanceObserverHost>
      observer_remote;
  DeclarativePerformanceObserver::Bind(
      main_rfh(), observer_remote.BindNewPipeAndPassReceiver());

  std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries;
  entries.push_back(blink::mojom::DeclarativePerformanceEntry::NewLcp(
      blink::mojom::DeclarativeLargestContentfulPaint::New(
          base::Milliseconds(150), 450, base::Milliseconds(150),
          base::Milliseconds(120), "hero-img",
          "https://user:password@example.com/hero.png#section2", "IMG")));
  observer_remote->DidObservePerformanceEntries(std::move(entries));
  observer_remote.FlushForTesting();

  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const auto& report = network_context_.reports()[0];

  const base::ListValue* entries_list = report.body.FindList("entries");
  ASSERT_TRUE(entries_list);
  ASSERT_GE(entries_list->size(), 1u);

  const base::Value& entry_val0 = (*entries_list)[0];
  const base::DictValue* lcp_entry = entry_val0.GetIfDict();
  ASSERT_TRUE(lcp_entry);

  const std::string* url = lcp_entry->FindString("url");
  ASSERT_TRUE(url);
  EXPECT_EQ(*url, "https://example.com/hero.png");
}

// Verifies that when a renderer crashes (crbug.com/558351483),
// DeclarativePerformanceObserver::OnFrameDeleted() queues its final report
// before RenderFrameHostImpl::RenderProcessGone() expires the reporting source
// via SendReportsAndRemoveSource().
TEST_F(DeclarativePerformanceObserverTest,
       FlushesBeforeSourceRemovalOnRenderProcessGone) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kPageURL);

  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &network_context_);
  static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition())
      ->SetNetworkContextForTesting(
          network_context_receiver.BindNewPipeAndPassRemote());

  DeclarativePerformanceObserverCoordinator::CreateForWebContents(
      web_contents());

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  // Create the observer directly without overriding StoragePartition so that
  // FlushMetrics() and RenderFrameHostImpl::RenderProcessGone() share
  // main_rfh()->GetStoragePartition()'s NetworkContext Mojo pipe.
  DeclarativePerformanceObserver::CreateForCurrentDocument(main_rfh(),
                                                           &navigation_handle);
  const base::UnguessableToken reporting_source =
      main_rfh()->GetReportingSource();

  static_cast<MockRenderProcessHost*>(main_rfh()->GetProcess())
      ->SimulateCrash();
  main_rfh()->GetStoragePartition()->FlushNetworkInterfaceForTesting();

  EXPECT_TRUE(network_context_.expired_sources().contains(reporting_source));
  EXPECT_EQ(network_context_.dropped_reports_due_to_expired_source(), 0u);
  EXPECT_THAT(
      network_context_.reports(),
      testing::Contains(testing::Field(&TestNetworkContext::Report::type,
                                       testing::Eq("performance-observer"))));
}

class DeclarativePerformanceObserverSameRFHTest
    : public DeclarativePerformanceObserverTest {
 public:
  DeclarativePerformanceObserverSameRFHTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{features::kRenderDocument,
                               features::kBackForwardCache});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that when a cross-document navigation commits in the same
// RenderFrameHost (crbug.com/558351483), replacing document_associated_data_
// flushes ~DeclarativePerformanceObserver() before
// RenderFrameHostImpl::DidCommitNavigationInternal() expires the previous
// document's reporting source via SendReportsAndRemoveSource().
TEST_F(DeclarativePerformanceObserverSameRFHTest,
       FlushesBeforeSourceRemovalOnSameRFHNavigation) {
  const GURL kPageURL1("https://example.com/index.html");
  const GURL kPageURL2("https://example.com/page2.html");
  const std::string kEndpoint("telemetry");

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kPageURL1);

  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &network_context_);
  static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition())
      ->SetNetworkContextForTesting(
          network_context_receiver.BindNewPipeAndPassRemote());

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL1, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  DeclarativePerformanceObserver::CreateForCurrentDocument(main_rfh(),
                                                           &navigation_handle);

  RenderFrameHost* const old_rfh = main_rfh();
  const base::UnguessableToken old_reporting_source =
      main_rfh()->GetReportingSource();

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kPageURL2);
  EXPECT_EQ(old_rfh, main_rfh());
  main_rfh()->GetStoragePartition()->FlushNetworkInterfaceForTesting();

  EXPECT_TRUE(
      network_context_.expired_sources().contains(old_reporting_source));
  EXPECT_FALSE(network_context_.expired_sources().contains(
      main_rfh()->GetReportingSource()));
  EXPECT_EQ(network_context_.dropped_reports_due_to_expired_source(), 0u);
  ASSERT_EQ(network_context_.reports().size(), 1u);
  EXPECT_EQ(network_context_.reports()[0].type, "performance-observer");
}

class DeclarativePerformanceObserverCrossRFHWithoutBFCacheTest
    : public DeclarativePerformanceObserverTest {
 public:
  DeclarativePerformanceObserverCrossRFHWithoutBFCacheTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kRenderDocument},
        /*disabled_features=*/{features::kBackForwardCache});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that when a cross-RenderFrameHost navigation destroys the previous
// RenderFrameHost without storing it in BackForwardCache (crbug.com/558351483),
// RenderFrameHostImpl::~RenderFrameHostImpl() flushes
// DeclarativePerformanceObserver before expiring the previous document's
// reporting source via SendReportsAndRemoveSource().
TEST_F(DeclarativePerformanceObserverCrossRFHWithoutBFCacheTest,
       FlushesBeforeSourceRemovalOnCrossRFHNavigation) {
  const GURL kPageURL1("https://example.com/index.html");
  const GURL kPageURL2("https://example.com/page2.html");
  const std::string kEndpoint("telemetry");

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kPageURL1);

  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &network_context_);
  static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition())
      ->SetNetworkContextForTesting(
          network_context_receiver.BindNewPipeAndPassRemote());

  DeclarativePerformanceObserverCoordinator::CreateForWebContents(
      web_contents());

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL1, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  DeclarativePerformanceObserver::CreateForCurrentDocument(main_rfh(),
                                                           &navigation_handle);

  const GlobalRenderFrameHostId old_rfh_id = main_rfh()->GetGlobalId();
  const base::UnguessableToken old_reporting_source =
      main_rfh()->GetReportingSource();

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kPageURL2);
  EXPECT_NE(old_rfh_id, main_rfh()->GetGlobalId());
  main_rfh()->GetStoragePartition()->FlushNetworkInterfaceForTesting();

  EXPECT_TRUE(
      network_context_.expired_sources().contains(old_reporting_source));
  EXPECT_FALSE(network_context_.expired_sources().contains(
      main_rfh()->GetReportingSource()));
  EXPECT_EQ(network_context_.dropped_reports_due_to_expired_source(), 0u);
  ASSERT_EQ(network_context_.reports().size(), 1u);
  EXPECT_EQ(network_context_.reports()[0].type, "performance-observer");
}

// Verifies that when WebContents is destroyed (e.g., tab closure,
// crbug.com/558351483), RenderFrameHostImpl::~RenderFrameHostImpl() flushes
// DeclarativePerformanceObserver before expiring the reporting source via
// SendReportsAndRemoveSource().
TEST_F(DeclarativePerformanceObserverTest,
       FlushesBeforeSourceRemovalOnWebContentsDestruction) {
  const GURL kPageURL("https://example.com/index.html");
  const std::string kEndpoint("telemetry");

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kPageURL);

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &network_context_);
  storage_partition->SetNetworkContextForTesting(
      network_context_receiver.BindNewPipeAndPassRemote());

  DeclarativePerformanceObserverCoordinator::CreateForWebContents(
      web_contents());

  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = kEndpoint;
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kVisibilityState);

  MockNavigationHandle navigation_handle(kPageURL, main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_in_primary_main_frame(true);
  navigation_handle.set_is_error_page(false);

  ON_CALL(navigation_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  DeclarativePerformanceObserver::CreateForCurrentDocument(main_rfh(),
                                                           &navigation_handle);

  const base::UnguessableToken reporting_source =
      main_rfh()->GetReportingSource();

  DeleteContents();
  storage_partition->FlushNetworkInterfaceForTesting();

  EXPECT_TRUE(network_context_.expired_sources().contains(reporting_source));
  EXPECT_EQ(network_context_.dropped_reports_due_to_expired_source(), 0u);
  ASSERT_EQ(network_context_.reports().size(), 1u);
  EXPECT_EQ(network_context_.reports()[0].type, "performance-observer");
}

// Verifies through `NavigationRequest` that post-header abort flushing:
// 1) skips renderer-only entry types (`mark`), opaque commit origins via
//    `GetOriginToCommit()` (`CSP: sandbox`), and throttle cancellations
//    (`CANCELING` / `WILL_FAIL_REQUEST`), and
// 2) immediately queues the session report (`navigation`, `visibility-state`,
//    and `session-end`) without `capture-early-failures` and expires the
//    transient reporting source on eligible pre-commit aborts.
TEST_F(DeclarativePerformanceObserverTest,
       FlushesAbortedPostHeaderNavigationForEligibleOriginsOnly) {
  const GURL kAbortedURL("https://user:pass@example.com/page?q=1#section");
  const GURL kSanitizedURL("https://example.com/page?q=1");
  web_contents()->WasShown();

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &network_context_);
  storage_partition->SetNetworkContextForTesting(
      network_context_receiver.BindNewPipeAndPassRemote());

  auto make_headers = [](std::string_view entry_types, bool sandbox = false) {
    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Reporting-Endpoints",
                       "telemetry_sink=\"https://example.com/report\"");
    headers->AddHeader(
        "Performance-Observer",
        base::StrCat(
            {"report-to=\"telemetry_sink\", entry-types=(", entry_types, ")"}));
    if (sandbox) {
      headers->AddHeader("Content-Security-Policy", "sandbox");
    }
    return headers;
  };

  // 1. Renderer-only entry types (`mark`) produce no browser-side entries.
  {
    auto sim = NavigationSimulator::CreateBrowserInitiated(kAbortedURL,
                                                           web_contents());
    sim->Start();
    sim->SetResponseHeaders(make_headers("\"mark\""));
    sim->AbortCommit();
    storage_partition->FlushNetworkInterfaceForTesting();
    EXPECT_TRUE(network_context_.reports().empty());
  }

  // 2. Opaque commit origin (`CSP: sandbox`) aborted before commit: no report.
  {
    auto sim = NavigationSimulator::CreateBrowserInitiated(kAbortedURL,
                                                           web_contents());
    sim->Start();
    sim->SetResponseHeaders(
        make_headers("\"navigation\" \"visibility-state\"", /*sandbox=*/true));
    sim->AbortCommit();
    storage_partition->FlushNetworkInterfaceForTesting();
    EXPECT_TRUE(network_context_.reports().empty());
  }

  // 3. Throttle `CANCEL` in `WillProcessResponse` (`CANCELING` /
  // `WILL_FAIL_REQUEST`): no report.
  {
    TestNavigationThrottleInserter inserter(
        web_contents(),
        base::BindRepeating([](NavigationThrottleRegistry& registry) {
          auto throttle = std::make_unique<TestNavigationThrottle>(registry);
          throttle->SetResponse(TestNavigationThrottle::WILL_PROCESS_RESPONSE,
                                TestNavigationThrottle::SYNCHRONOUS,
                                NavigationThrottle::CANCEL);
          registry.AddThrottle(std::move(throttle));
        }));
    auto sim = NavigationSimulator::CreateBrowserInitiated(kAbortedURL,
                                                           web_contents());
    sim->Start();
    sim->SetResponseHeaders(
        make_headers("\"navigation\" \"visibility-state\""));
    sim->ReadyToCommit();
    storage_partition->FlushNetworkInterfaceForTesting();
    EXPECT_TRUE(network_context_.reports().empty());
  }

  // 4. Eligible secure non-opaque navigation aborted before commit: flushes
  // immediately without `capture-early-failures` and expires the source.
  {
    auto sim = NavigationSimulator::CreateBrowserInitiated(kAbortedURL,
                                                           web_contents());
    sim->Start();
    sim->SetResponseHeaders(
        make_headers("\"navigation\" \"visibility-state\""));
    sim->AbortCommit();
    storage_partition->FlushNetworkInterfaceForTesting();
  }

  ASSERT_EQ(network_context_.reports().size(), 1u);
  EXPECT_EQ(network_context_.dropped_reports_due_to_expired_source(), 0u);
  const auto& report = network_context_.reports()[0];
  EXPECT_EQ(report.type, "performance-observer");
  EXPECT_EQ(report.group, "telemetry_sink");
  EXPECT_EQ(report.url, kSanitizedURL);
  ASSERT_TRUE(report.reporting_source.has_value());
  EXPECT_TRUE(
      network_context_.expired_sources().contains(*report.reporting_source));

  const base::ListValue* entries = report.body.FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries->size(), 3u);
  EXPECT_EQ(*(*entries)[0].GetDict().FindString("entryType"), "navigation");
  EXPECT_EQ(*(*entries)[0].GetDict().FindString("name"), kSanitizedURL.spec());
  EXPECT_EQ(*(*entries)[1].GetDict().FindString("entryType"),
            "visibility-state");
  EXPECT_EQ(*(*entries)[1].GetDict().FindString("name"), "visible");
  EXPECT_EQ(*(*entries)[2].GetDict().FindString("entryType"), "session-end");
}

// Verifies that all four browser-synthesized `navigation` entry paths emit the
// same serialized key set as `SerializeNavigationTimingData()`.
TEST_F(DeclarativePerformanceObserverTest,
       AllBrowserNavigationPathsEmitIdenticalStableKeySet) {
  auto extract_keys = [](const base::DictValue& dict) {
    std::set<std::string> keys;
    for (const auto [key, _] : dict) {
      keys.insert(key);
    }
    return keys;
  };

  auto baseline = blink::mojom::PerformanceNavigationTimingData::New();
  baseline->entry = blink::mojom::PerformanceEntryData::New();
  baseline->resource = blink::mojom::PerformanceResourceTimingData::New();
  if (base::FeatureList::IsEnabled(
          blink::features::kServiceWorkerStaticRouterTimingInfo)) {
    baseline->resource->worker_router_timing =
        blink::mojom::ServiceWorkerRouterTimingData::New();
  }
  const std::set<std::string> expected_keys = extract_keys(
      DeclarativePerformanceObserver::SerializeNavigationTimingData(*baseline));
  ASSERT_EQ(expected_keys.size(), 50u);

  const GURL kPageURL("https://example.com/index.html");
  const url::Origin kOrigin = url::Origin::Create(kPageURL);
  auto policy = network::mojom::DeclarativePerformanceObserverPolicy::New();
  policy->reporting_endpoint = "telemetry";
  policy->entry_types.push_back(
      network::mojom::PerformanceEntryType::kNavigation);

  // 1. Committed fallback and 2. BackForwardCache restore.
  const base::TimeTicks nav_start = base::TimeTicks::Now();
  NavigationHandleTiming timing;
  testing::NiceMock<MockNavigationHandle> commit_handle(kPageURL, main_rfh());
  commit_handle.set_has_committed(true);
  ON_CALL(commit_handle, NavigationStart())
      .WillByDefault(testing::Return(nav_start));
  ON_CALL(commit_handle, GetNavigationHandleTiming())
      .WillByDefault(testing::ReturnRef(timing));
  ON_CALL(commit_handle, GetDeclarativePerformanceObserverPolicy())
      .WillByDefault(testing::Return(policy.get()));

  CreateObserver(&commit_handle);
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);
  observer->OnEnterBFCache();
  const base::DictValue* committed_entry = FirstReportEntry();
  ASSERT_TRUE(committed_entry);
  EXPECT_EQ(extract_keys(*committed_entry), expected_keys);

  network_context_.ClearReports();
  testing::NiceMock<MockNavigationHandle> restore_handle(kPageURL, main_rfh());
  restore_handle.set_has_committed(true);
  restore_handle.set_is_served_from_bfcache(true);
  observer->OnDidFinishNavigation(&restore_handle);
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());
  const base::DictValue* bfcache_entry = FirstReportEntry();
  ASSERT_TRUE(bfcache_entry);
  EXPECT_EQ(extract_keys(*bfcache_entry), expected_keys);

  // 3. Aborted post-header navigation.
  network_context_.ClearReports();
  DeclarativePerformanceObserver::FlushAbortedPostHeaderNavigation(
      &commit_handle, kOrigin, &storage_partition_, std::nullopt);
  const base::DictValue* aborted_entry = FirstReportEntry();
  ASSERT_TRUE(aborted_entry);
  EXPECT_EQ(extract_keys(*aborted_entry), expected_keys);

  // 4. Pre-header early failure stored in
  // `DeclarativePerformanceObserverStore`.
  auto* partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  ASSERT_TRUE(partition);
  DeclarativePerformanceObserverStore* store =
      partition->GetDeclarativePerformanceObserverStore();
  ASSERT_TRUE(store);
  store->SetEarlyFailurePolicy(kOrigin, true);
  DeclarativePerformanceObserver::RecordEarlyNavigationFailure(&commit_handle,
                                                               partition);
  FlushStore(store, kOrigin);

  base::ListValue early_reports;
  base::RunLoop take_loop;
  store->TakeEarlyFailureReports(
      kOrigin, base::BindOnce(
                   [](base::ListValue* out, base::OnceClosure quit,
                      base::ListValue res) {
                     *out = std::move(res);
                     std::move(quit).Run();
                   },
                   &early_reports, take_loop.QuitClosure()));
  take_loop.Run();
  ASSERT_EQ(early_reports.size(), 1u);
  const base::DictValue* early_entry = early_reports[0].GetIfDict();
  ASSERT_TRUE(early_entry);
  EXPECT_EQ(extract_keys(*early_entry), expected_keys);
  EXPECT_THAT(early_entry->FindDouble("duration"),
              testing::Optional(testing::Ge(0.0)));
}

// Standalone `TEST()` avoids thread-pool races with `ScopedFeatureList`.
TEST(DeclarativePerformanceObserverSerializationTest,
     CoversOptionalFieldsNestedObjectsAndEnums) {
  auto make_base_data = []() {
    auto data = blink::mojom::PerformanceNavigationTimingData::New();
    data->entry = blink::mojom::PerformanceEntryData::New();
    data->entry->name = "https://example.com/";
    data->resource = blink::mojom::PerformanceResourceTimingData::New();
    data->resource->initiator_type = "navigation";
    data->resource->render_blocking_status =
        blink::mojom::RenderBlockingStatusType::kNonBlocking;
    data->resource->worker_router_timing =
        blink::mojom::ServiceWorkerRouterTimingData::New();
    return data;
  };

  // Sub-scenario 1: All optional/nested fields populated (51 keys including
  // `initiatorUrl`, non-finite `serverTiming.duration` -> null, and engaged
  // empty `notRestoredReasons.url` -> `""`).
  {
    base::test::ScopedFeatureList enable_router_source_fields;
    enable_router_source_fields.InitAndEnableFeature(
        blink::features::kServiceWorkerStaticRouterTimingRouterSourceFields);

    auto data = make_base_data();
    data->entry->duration = 500.0;
    data->entry->navigation_id = 3000000000ULL;

    auto& resource = *data->resource;
    resource.delivery_type = "cache";
    resource.next_hop_protocol = "h3";
    resource.render_blocking_status =
        blink::mojom::RenderBlockingStatusType::kBlocking;
    resource.content_type = "text/html";
    resource.content_encoding = "br";
    resource.worker_start = 1.0;
    resource.worker_router_timing->router_evaluation_start = 2.0;
    resource.worker_router_timing->cache_lookup_start = 3.0;
    resource.worker_router_timing->matched_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kCache;
    resource.worker_router_timing->final_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kNetwork;
    resource.initiator_url = GURL("https://user:pass@init.test/#secret");
    resource.redirect_start = 4.0;
    resource.redirect_end = 5.0;
    resource.fetch_start = 6.0;
    resource.domain_lookup_start = 7.0;
    resource.domain_lookup_end = 8.0;
    resource.connect_start = 9.0;
    resource.secure_connection_start = 10.0;
    resource.connect_end = 11.0;
    resource.request_start = 12.0;
    resource.response_start = 13.0;
    resource.first_interim_response_start = 14.0;
    resource.final_response_headers_start = 15.0;
    resource.response_end = 16.0;
    resource.transfer_size = 1000u;
    resource.encoded_body_size = 800u;
    resource.decoded_body_size = 1600u;
    resource.response_status = 200u;
    resource.server_timing.push_back(
        blink::mojom::ServerTimingInfo::New("db", 12.5, "primary"));
    resource.server_timing.push_back(blink::mojom::ServerTimingInfo::New(
        "pos-inf", std::numeric_limits<double>::infinity(), ""));
    resource.server_timing.push_back(blink::mojom::ServerTimingInfo::New(
        "neg-inf", -std::numeric_limits<double>::infinity(), ""));
    resource.server_timing.push_back(blink::mojom::ServerTimingInfo::New(
        "nan", std::numeric_limits<double>::quiet_NaN(), "bad"));

    data->unload_event_start = 17.0;
    data->unload_event_end = 18.0;
    data->dom_interactive = 19.0;
    data->dom_content_loaded_event_start = 20.0;
    data->dom_content_loaded_event_end = 21.0;
    data->dom_complete = 22.0;
    data->load_event_start = 23.0;
    data->load_event_end = 24.0;
    data->type = blink::mojom::NavigationTimingType::kPrerender;
    data->redirect_count = 2u;
    data->activation_start = 25.0;
    data->critical_ch_restart = 26.0;

    auto child_null_url = blink::mojom::NotRestoredReasonsData::New();
    child_null_url->src = "https://cross.test/frame";
    child_null_url->id = "child-id";
    child_null_url->name = "child-name";

    auto child_empty_url = blink::mojom::NotRestoredReasonsData::New();
    child_empty_url->url = GURL();

    auto not_restored_reasons_root =
        blink::mojom::NotRestoredReasonsData::New();
    not_restored_reasons_root->url =
        GURL("https://user:pass@example.com/#frag");
    not_restored_reasons_root->reasons.emplace();
    not_restored_reasons_root->reasons->push_back(
        blink::mojom::NotRestoredReasonDetailsData::New("websocket"));
    not_restored_reasons_root->children.emplace();
    not_restored_reasons_root->children->push_back(std::move(child_null_url));
    not_restored_reasons_root->children->push_back(std::move(child_empty_url));
    data->not_restored_reasons = std::move(not_restored_reasons_root);

    data->confidence = blink::mojom::PerformanceTimingConfidenceData::New(
        0.25, blink::mojom::ConfidenceLevel::kHigh);

    base::DictValue dict =
        DeclarativePerformanceObserver::SerializeNavigationTimingData(*data);
    EXPECT_THAT(dict, base::test::IsJson(R"json({
      "name": "https://example.com/",
      "entryType": "navigation",
      "startTime": 0.0,
      "duration": 500.0,
      "navigationId": 3000000000.0,
      "initiatorType": "navigation",
      "deliveryType": "cache",
      "nextHopProtocol": "h3",
      "renderBlockingStatus": "blocking",
      "contentType": "text/html",
      "contentEncoding": "br",
      "workerStart": 1.0,
      "workerRouterEvaluationStart": 2.0,
      "workerCacheLookupStart": 3.0,
      "workerMatchedRouterSource": "cache",
      "workerFinalRouterSource": "network",
      "workerMatchedSourceType": "cache",
      "workerFinalSourceType": "network",
      "initiatorUrl": "https://init.test/",
      "redirectStart": 4.0,
      "redirectEnd": 5.0,
      "fetchStart": 6.0,
      "domainLookupStart": 7.0,
      "domainLookupEnd": 8.0,
      "connectStart": 9.0,
      "secureConnectionStart": 10.0,
      "connectEnd": 11.0,
      "requestStart": 12.0,
      "responseStart": 13.0,
      "firstInterimResponseStart": 14.0,
      "finalResponseHeadersStart": 15.0,
      "responseEnd": 16.0,
      "transferSize": 1000.0,
      "encodedBodySize": 800.0,
      "decodedBodySize": 1600.0,
      "responseStatus": 200,
      "serverTiming": [
        {"name": "db", "duration": 12.5, "description": "primary"},
        {"name": "pos-inf", "duration": null, "description": ""},
        {"name": "neg-inf", "duration": null, "description": ""},
        {"name": "nan", "duration": null, "description": "bad"}
      ],
      "unloadEventStart": 17.0,
      "unloadEventEnd": 18.0,
      "domInteractive": 19.0,
      "domContentLoadedEventStart": 20.0,
      "domContentLoadedEventEnd": 21.0,
      "domComplete": 22.0,
      "loadEventStart": 23.0,
      "loadEventEnd": 24.0,
      "type": "prerender",
      "redirectCount": 2,
      "activationStart": 25.0,
      "criticalCHRestart": 26.0,
      "notRestoredReasons": {
        "src": null,
        "id": null,
        "name": null,
        "url": "https://example.com/",
        "reasons": [{"reason": "websocket"}],
        "children": [
          {
            "src": "https://cross.test/frame",
            "id": "child-id",
            "name": "child-name",
            "url": null,
            "reasons": null,
            "children": null
          },
          {
            "src": null,
            "id": null,
            "name": null,
            "url": "",
            "reasons": null,
            "children": null
          }
        ]
      },
      "confidence": {
        "randomizedTriggerRate": 0.25,
        "value": "high"
      }
    })json"));
  }

  // Sub-scenario 2: Router-source killswitch disabled, optional fields absent,
  // race source enums, and engaged empty `initiatorUrl` -> `""`.
  {
    base::test::ScopedFeatureList disable_router_source_fields;
    disable_router_source_fields.InitAndDisableFeature(
        blink::features::kServiceWorkerStaticRouterTimingRouterSourceFields);
    auto data = make_base_data();
    data->resource->worker_router_timing->matched_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kFetchEvent;
    data->confidence = blink::mojom::PerformanceTimingConfidenceData::New(
        0.5, blink::mojom::ConfidenceLevel::kLow);

    base::DictValue dict =
        DeclarativePerformanceObserver::SerializeNavigationTimingData(*data);
    EXPECT_EQ(dict.size(), 48u);
    EXPECT_EQ(dict.Find("workerMatchedRouterSource"), nullptr);
    EXPECT_EQ(dict.Find("workerFinalRouterSource"), nullptr);
    EXPECT_EQ(dict.FindStr("workerMatchedSourceType"), "fetch-event");
    EXPECT_EQ(dict.FindStr("workerFinalSourceType"), "");
    EXPECT_EQ(dict.Find("initiatorUrl"), nullptr);
    EXPECT_THAT(dict, base::test::DictionaryHasValue("notRestoredReasons",
                                                     base::Value()));
    const base::DictValue* confidence = dict.FindDict("confidence");
    ASSERT_TRUE(confidence);
    EXPECT_EQ(confidence->FindStr("value"), "low");

    data->resource->worker_router_timing->matched_source_type = network::mojom::
        ServiceWorkerRouterSourceType::kRaceNetworkAndFetchEvent;
    data->resource->worker_router_timing->final_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndCache;
    base::DictValue race_dict =
        DeclarativePerformanceObserver::SerializeNavigationTimingData(*data);
    EXPECT_EQ(race_dict.FindStr("workerMatchedSourceType"),
              "race-network-and-fetch-handler");
    EXPECT_EQ(race_dict.FindStr("workerFinalSourceType"),
              "race-network-and-cache");

    // Engaged empty/invalid `GURL()` must serialize as `""` (not omitted).
    data->resource->initiator_url = GURL();
    base::DictValue empty_url_dict =
        DeclarativePerformanceObserver::SerializeNavigationTimingData(*data);
    EXPECT_EQ(empty_url_dict.FindStr("initiatorUrl"), "");
  }

  // Sub-scenario 3: Null `worker_router_timing` omits all 6 static router
  // fields even when the router-source feature is enabled (44 keys without
  // `initiatorUrl`), null `confidence` serializes as JSON `null`, and
  // remaining `RenderBlockingStatusType` / `NavigationTimingType` enums map to
  // their `toJSON()` strings.
  {
    base::test::ScopedFeatureList enable_router_source_fields;
    enable_router_source_fields.InitAndEnableFeature(
        blink::features::kServiceWorkerStaticRouterTimingRouterSourceFields);
    auto data = make_base_data();
    data->resource->worker_router_timing.reset();
    base::DictValue no_router_dict =
        DeclarativePerformanceObserver::SerializeNavigationTimingData(*data);
    EXPECT_EQ(no_router_dict.size(), 44u);
    EXPECT_EQ(no_router_dict.Find("workerRouterEvaluationStart"), nullptr);
    EXPECT_EQ(no_router_dict.Find("workerCacheLookupStart"), nullptr);
    EXPECT_EQ(no_router_dict.Find("workerMatchedRouterSource"), nullptr);
    EXPECT_EQ(no_router_dict.Find("workerFinalRouterSource"), nullptr);
    EXPECT_EQ(no_router_dict.Find("workerMatchedSourceType"), nullptr);
    EXPECT_EQ(no_router_dict.Find("workerFinalSourceType"), nullptr);
    EXPECT_EQ(no_router_dict.FindStr("renderBlockingStatus"), "non-blocking");
    EXPECT_THAT(no_router_dict,
                base::test::DictionaryHasValue("confidence", base::Value()));

    const struct {
      blink::mojom::NavigationTimingType type;
      const char* expected;
    } kTypeCases[] = {
        {blink::mojom::NavigationTimingType::kNavigate, "navigate"},
        {blink::mojom::NavigationTimingType::kReload, "reload"},
        {blink::mojom::NavigationTimingType::kBackForward, "back_forward"},
    };
    for (const auto& c : kTypeCases) {
      data->type = c.type;
      base::DictValue type_dict =
          DeclarativePerformanceObserver::SerializeNavigationTimingData(*data);
      EXPECT_EQ(type_dict.FindStr("type"), c.expected);
    }
  }
}

blink::mojom::PerformanceNavigationTimingDataPtr MakeValidRendererNavData(
    std::string name = "https://example.com/index.html",
    blink::mojom::NavigationTimingType type =
        blink::mojom::NavigationTimingType::kNavigate) {
  return blink::mojom::PerformanceNavigationTimingData::New(
      blink::mojom::PerformanceEntryData::New(std::move(name), 0.0, 100.0, 1u),
      blink::mojom::PerformanceResourceTimingData::New(
          "navigation", "", "h2",
          blink::mojom::RenderBlockingStatusType::kNonBlocking, "text/html", "",
          0.0, /*worker_router_timing=*/nullptr, /*initiator_url=*/std::nullopt,
          0.0, 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 0.0, 8.0, 9.0, 500u,
          400u, 800u, 200u, std::vector<blink::mojom::ServerTimingInfoPtr>()),
      0.0, 0.0, 20.0, 25.0, 30.0, 35.0, 40.0, 45.0, type, 0u, 0.0, 0.0,
      /*not_restored_reasons=*/nullptr, /*confidence=*/nullptr);
}

TEST_F(DeclarativePerformanceObserverTest,
       RendererNavigationEntryReplacesFallbackSanitizesNameAndPreservesType) {
  const GURL kCommittedURL("https://user:pass@example.com/prerender.html#sec");
  const GURL kExpectedSanitizedURL("https://example.com/prerender.html");
  const base::TimeTicks nav_start = base::TimeTicks::Now();

  CreateNavigationObserver(kCommittedURL,
                           {network::mojom::PerformanceEntryType::kNavigation,
                            network::mojom::PerformanceEntryType::kMark},
                           nav_start);
  auto remote = BindObserverRemote();

  auto nav =
      MakeValidRendererNavData("https://spoofed.example/ignored",
                               blink::mojom::NavigationTimingType::kReload);
  nav->activation_start = 29.0;
  // `Server-Timing` `dur` may validly be +/-Infinity or negative from HTTP
  // headers, so non-finite values serialize to JSON `null` without
  // ReportBadMessage while finite negatives are preserved.
  nav->resource->server_timing.push_back(blink::mojom::ServerTimingInfo::New(
      "overflow", std::numeric_limits<double>::infinity(), ""));
  nav->resource->server_timing.push_back(
      blink::mojom::ServerTimingInfo::New("neg", -1.5, ""));
  nav->confidence = blink::mojom::PerformanceTimingConfidenceData::New(
      0.25, blink::mojom::ConfidenceLevel::kHigh);

  std::vector<blink::mojom::DeclarativePerformanceEntryPtr> batch;
  batch.push_back(blink::mojom::DeclarativePerformanceEntry::NewMark(
      blink::mojom::DeclarativePerformanceMark::New(
          "mark_a", base::Milliseconds(1), std::nullopt)));
  batch.push_back(
      blink::mojom::DeclarativePerformanceEntry::NewNavigation(std::move(nav)));
  remote->DidObservePerformanceEntries(std::move(batch));
  remote.FlushForTesting();

  // Prerender activation must not clobber the renderer snapshot's
  // `activationStart`.
  MockNavigationHandle activation_handle(kCommittedURL, main_rfh());
  activation_handle.set_has_committed(true);
  activation_handle.set_is_prerendered_page_activation(true);
  ON_CALL(activation_handle, NavigationStart())
      .WillByDefault(testing::Return(nav_start + base::Milliseconds(123)));
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);
  observer->OnPrerenderActivation(&activation_handle);

  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  ASSERT_EQ(network_context_.reports().size(), 1u);
  const base::ListValue* entries =
      network_context_.reports()[0].body.FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries->size(), 3u);

  const base::DictValue* nav_entry = (*entries)[0].GetIfDict();
  ASSERT_TRUE(nav_entry);
  EXPECT_EQ(nav_entry->FindStr("name"), kExpectedSanitizedURL.spec());
  EXPECT_EQ(nav_entry->FindStr("entryType"), "navigation");
  EXPECT_EQ(nav_entry->FindStr("type"), "reload");
  EXPECT_THAT(nav_entry->FindDouble("fetchStart"),
              testing::Optional(testing::DoubleEq(1.0)));
  EXPECT_THAT(nav_entry->FindDouble("activationStart"),
              testing::Optional(testing::DoubleEq(29.0)));
  EXPECT_THAT(nav_entry->FindDouble("domComplete"),
              testing::Optional(testing::DoubleEq(35.0)));
  const base::DictValue* confidence = nav_entry->FindDict("confidence");
  ASSERT_TRUE(confidence);
  EXPECT_THAT(confidence->FindDouble("randomizedTriggerRate"),
              testing::Optional(testing::DoubleEq(0.25)));
  const base::ListValue* st = nav_entry->FindList("serverTiming");
  ASSERT_TRUE(st);
  ASSERT_EQ(st->size(), 2u);
  const base::DictValue* overflow_timing = (*st)[0].GetIfDict();
  ASSERT_TRUE(overflow_timing);
  EXPECT_THAT(*overflow_timing,
              base::test::DictionaryHasValue("duration", base::Value()));
  const base::DictValue* neg_timing = (*st)[1].GetIfDict();
  ASSERT_TRUE(neg_timing);
  EXPECT_THAT(neg_timing->FindDouble("duration"),
              testing::Optional(testing::DoubleEq(-1.5)));
  const base::DictValue* mark_entry = (*entries)[1].GetIfDict();
  ASSERT_TRUE(mark_entry);
  EXPECT_EQ(mark_entry->FindStr("name"), "mark_a");
  const base::DictValue* session_end_entry = (*entries)[2].GetIfDict();
  ASSERT_TRUE(session_end_entry);
  EXPECT_EQ(session_end_entry->FindStr("entryType"), "session-end");
}

TEST_F(DeclarativePerformanceObserverTest,
       RejectsInvalidUtf8InRendererNavigationEntry) {
  constexpr const char* kInvalidUtf8 = "\xFF\xFE";
  auto expect_bad_with = [&](auto mutate) {
    auto data = MakeValidRendererNavData();
    mutate(*data);
    ExpectInvalidNavigationBadMessage(std::move(data));
  };

  expect_bad_with([&](auto& d) { d.entry->name = kInvalidUtf8; });
  expect_bad_with([&](auto& d) { d.resource->initiator_type = kInvalidUtf8; });
  expect_bad_with([&](auto& d) { d.resource->delivery_type = kInvalidUtf8; });
  expect_bad_with(
      [&](auto& d) { d.resource->next_hop_protocol = kInvalidUtf8; });
  expect_bad_with([&](auto& d) { d.resource->content_type = kInvalidUtf8; });
  expect_bad_with(
      [&](auto& d) { d.resource->content_encoding = kInvalidUtf8; });
  expect_bad_with([&](auto& d) {
    d.resource->server_timing.push_back(
        blink::mojom::ServerTimingInfo::New(kInvalidUtf8, 1.0, "ok"));
  });
  expect_bad_with([&](auto& d) {
    d.resource->server_timing.push_back(
        blink::mojom::ServerTimingInfo::New("ok", 1.0, kInvalidUtf8));
  });
  expect_bad_with([&](auto& d) {
    d.not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        kInvalidUtf8, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt);
  });
  expect_bad_with([&](auto& d) {
    d.not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, kInvalidUtf8, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt);
  });
  expect_bad_with([&](auto& d) {
    d.not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, kInvalidUtf8, std::nullopt, std::nullopt,
        std::nullopt);
  });
  expect_bad_with([&](auto& d) {
    std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr> reasons;
    reasons.push_back(
        blink::mojom::NotRestoredReasonDetailsData::New(kInvalidUtf8));
    d.not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, std::nullopt, GURL("https://example.com/"),
        std::move(reasons),
        std::vector<blink::mojom::NotRestoredReasonsDataPtr>());
  });
  expect_bad_with([&](auto& d) {
    std::vector<blink::mojom::NotRestoredReasonsDataPtr> children;
    children.push_back(blink::mojom::NotRestoredReasonsData::New(
        kInvalidUtf8, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt));
    d.not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, std::nullopt, GURL("https://example.com/"),
        std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr>(),
        std::move(children));
  });
}

TEST_F(DeclarativePerformanceObserverTest,
       RejectsInvalidRendererNavigationTimestamps) {
  for (double bad : {std::numeric_limits<double>::quiet_NaN(),
                     std::numeric_limits<double>::infinity(), -0.1}) {
    auto data = MakeValidRendererNavData();
    data->dom_interactive = bad;
    ExpectInvalidNavigationBadMessage(std::move(data));
  }
  {
    auto data = MakeValidRendererNavData();
    data->resource->response_start = std::numeric_limits<double>::infinity();
    ExpectInvalidNavigationBadMessage(std::move(data));
  }
  for (double bad : {std::numeric_limits<double>::quiet_NaN(),
                     std::numeric_limits<double>::infinity(), -0.1}) {
    auto eval_data = MakeValidRendererNavData();
    eval_data->resource->worker_router_timing =
        blink::mojom::ServiceWorkerRouterTimingData::New(
            /*router_evaluation_start=*/bad, /*cache_lookup_start=*/0.0,
            /*matched_source_type=*/std::nullopt,
            /*final_source_type=*/std::nullopt);
    ExpectInvalidNavigationBadMessage(std::move(eval_data));

    auto cache_data = MakeValidRendererNavData();
    cache_data->resource->worker_router_timing =
        blink::mojom::ServiceWorkerRouterTimingData::New(
            /*router_evaluation_start=*/0.0, /*cache_lookup_start=*/bad,
            /*matched_source_type=*/std::nullopt,
            /*final_source_type=*/std::nullopt);
    ExpectInvalidNavigationBadMessage(std::move(cache_data));
  }
}

TEST_F(DeclarativePerformanceObserverTest,
       RejectsInvalidRendererConfidenceTriggerRate) {
  for (double bad_rate :
       {std::numeric_limits<double>::infinity(), -0.01, 1.01}) {
    auto data = MakeValidRendererNavData();
    data->confidence = blink::mojom::PerformanceTimingConfidenceData::New(
        bad_rate, blink::mojom::ConfidenceLevel::kLow);
    ExpectInvalidNavigationBadMessage(std::move(data));
  }
}

TEST_F(DeclarativePerformanceObserverTest,
       ValidatesNotRestoredReasonsDepthLimit) {
  auto make_nrr_chain = [](size_t depth) {
    auto node = blink::mojom::NotRestoredReasonsData::New();
    for (size_t i = 0; i < depth; ++i) {
      std::vector<blink::mojom::NotRestoredReasonsDataPtr> children;
      children.push_back(std::move(node));
      node = blink::mojom::NotRestoredReasonsData::New(
          std::nullopt, std::nullopt, std::nullopt,
          GURL("https://example.com/frame"),
          std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr>(),
          std::move(children));
    }
    return node;
  };

  // Depth equal to `kMaxNotRestoredReasonsDepth` is accepted.
  {
    CreateNavigationObserver(GURL("https://example.com/index.html"));
    auto remote = BindObserverRemote();
    auto data = MakeValidRendererNavData();
    data->not_restored_reasons =
        make_nrr_chain(blink::mojom::kMaxNotRestoredReasonsDepth);
    SendNavigationEntry(remote, std::move(data));
    auto* observer =
        DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
    ASSERT_TRUE(observer);
    ASSERT_TRUE(observer->GetNavigationEntryForTesting());
    EXPECT_TRUE(observer->GetNavigationEntryForTesting()->FindDict(
        "notRestoredReasons"));
  }

  // Depth exceeding `kMaxNotRestoredReasonsDepth` triggers ReportBadMessage.
  {
    auto data = MakeValidRendererNavData();
    data->not_restored_reasons =
        make_nrr_chain(blink::mojom::kMaxNotRestoredReasonsDepth + 1);
    ExpectInvalidNavigationBadMessage(std::move(data));
  }
}

TEST_F(DeclarativePerformanceObserverTest,
       RejectsInvalidNotRestoredReasonsMasking) {
  // Cross-origin masked node (`url` null) with non-null `reasons`.
  {
    auto data = MakeValidRendererNavData();
    std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr> reasons;
    reasons.push_back(blink::mojom::NotRestoredReasonDetailsData::New("ws"));
    data->not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, std::nullopt, /*url=*/std::nullopt,
        std::move(reasons), /*children=*/std::nullopt);
    ExpectInvalidNavigationBadMessage(std::move(data));
  }

  // Cross-origin masked node (`url` null) with non-null `children`.
  {
    auto data = MakeValidRendererNavData();
    std::vector<blink::mojom::NotRestoredReasonsDataPtr> children;
    children.push_back(blink::mojom::NotRestoredReasonsData::New());
    data->not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, std::nullopt, /*url=*/std::nullopt,
        /*reasons=*/std::nullopt, std::move(children));
    ExpectInvalidNavigationBadMessage(std::move(data));
  }

  // Same-origin node (`url` non-null) with null `reasons`.
  {
    auto data = MakeValidRendererNavData();
    data->not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, std::nullopt, GURL("https://example.com/"),
        /*reasons=*/std::nullopt,
        std::vector<blink::mojom::NotRestoredReasonsDataPtr>());
    ExpectInvalidNavigationBadMessage(std::move(data));
  }

  // Same-origin node (`url` non-null) with null `children`.
  {
    auto data = MakeValidRendererNavData();
    data->not_restored_reasons = blink::mojom::NotRestoredReasonsData::New(
        std::nullopt, std::nullopt, std::nullopt, GURL("https://example.com/"),
        std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr>(),
        /*children=*/std::nullopt);
    ExpectInvalidNavigationBadMessage(std::move(data));
  }
}

TEST_F(DeclarativePerformanceObserverTest,
       IgnoresRendererNavigationEntryWhenNavigationTypeDisabled) {
  CreateNavigationObserver(GURL("https://example.com/index.html"),
                           {network::mojom::PerformanceEntryType::kMark});
  auto remote = BindObserverRemote();
  SendNavigationEntry(remote, MakeValidRendererNavData());
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);
  EXPECT_EQ(observer->GetNavigationEntryForTesting(), nullptr);
}

TEST_F(DeclarativePerformanceObserverTest,
       IgnoresRendererNavigationEntryAfterBFCacheRestore) {
  const GURL kPageURL("https://example.com/index.html");
  CreateNavigationObserver(kPageURL);
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);
  observer->OnEnterBFCache();
  network_context_.ClearReports();

  MockNavigationHandle restore_handle(kPageURL, main_rfh());
  restore_handle.set_has_committed(true);
  restore_handle.set_is_served_from_bfcache(true);
  observer->OnDidFinishNavigation(&restore_handle);

  auto remote = BindObserverRemote();
  SendNavigationEntry(remote, MakeValidRendererNavData());
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());

  const base::DictValue* nav_entry = FirstReportEntry();
  ASSERT_TRUE(nav_entry);
  EXPECT_EQ(nav_entry->FindStr("type"), "back_forward");
  EXPECT_THAT(nav_entry->FindDouble("domComplete"),
              testing::Optional(testing::DoubleEq(0.0)));
}

TEST_F(DeclarativePerformanceObserverTest,
       DropsOversizedRendererNavigationEntryPreservingFallback) {
  CreateNavigationObserver(GURL("https://example.com/index.html"));
  {
    auto remote = BindObserverRemote();
    auto oversized = MakeValidRendererNavData();
    oversized->dom_complete = 999.0;
    oversized->resource->server_timing.push_back(
        blink::mojom::ServerTimingInfo::New("huge", 1.0,
                                            std::string(700 * 1024, 'x')));
    SendNavigationEntry(remote, std::move(oversized));
  }
  DeclarativePerformanceObserver::DeleteForCurrentDocument(main_rfh());
  const base::DictValue* nav_entry = FirstReportEntry();
  ASSERT_TRUE(nav_entry);
  EXPECT_THAT(nav_entry->FindDouble("domComplete"),
              testing::Optional(testing::DoubleEq(0.0)));
}

TEST_F(DeclarativePerformanceObserverTest,
       EnforcesDocumentBufferLimitOnWideNotRestoredReasonsTree) {
  CreateNavigationObserver(GURL("https://example.com/index.html"));
  auto nrr_remote = BindObserverRemote();
  auto* observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(observer);

  // A wide tree (>1024 nodes) within `kMaxDocumentBufferBytes` is accepted
  // without triggering ReportBadMessage.
  {
    auto valid_wide = MakeValidRendererNavData();
    valid_wide->dom_complete = 77.0;
    std::vector<blink::mojom::NotRestoredReasonsDataPtr> children;
    children.reserve(1025);
    for (int i = 0; i < 1025; ++i) {
      children.push_back(blink::mojom::NotRestoredReasonsData::New());
    }
    valid_wide->not_restored_reasons =
        blink::mojom::NotRestoredReasonsData::New(
            std::nullopt, std::nullopt, std::nullopt,
            GURL("https://example.com/"),
            std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr>(),
            std::move(children));
    SendNavigationEntry(nrr_remote, std::move(valid_wide));
    EXPECT_TRUE(nrr_remote.is_connected());
    ASSERT_TRUE(observer->GetNavigationEntryForTesting());
    EXPECT_THAT(
        observer->GetNavigationEntryForTesting()->FindDouble("domComplete"),
        testing::Optional(testing::DoubleEq(77.0)));
  }

  // A tree exceeding `kMaxDocumentBufferBytes` is dropped silently while
  // preserving the previously stored snapshot.
  {
    auto oversized_nrr = MakeValidRendererNavData();
    oversized_nrr->dom_complete = 888.0;
    std::vector<blink::mojom::NotRestoredReasonsDataPtr> children;
    children.reserve(100);
    for (int i = 0; i < 100; ++i) {
      children.push_back(blink::mojom::NotRestoredReasonsData::New(
          std::string(8 * 1024, 's'), std::nullopt, std::nullopt, std::nullopt,
          std::nullopt, std::nullopt));
    }
    oversized_nrr->not_restored_reasons =
        blink::mojom::NotRestoredReasonsData::New(
            std::nullopt, std::nullopt, std::nullopt,
            GURL("https://example.com/"),
            std::vector<blink::mojom::NotRestoredReasonDetailsDataPtr>(),
            std::move(children));
    SendNavigationEntry(nrr_remote, std::move(oversized_nrr));
    EXPECT_TRUE(nrr_remote.is_connected());
    ASSERT_TRUE(observer->GetNavigationEntryForTesting());
    EXPECT_THAT(
        observer->GetNavigationEntryForTesting()->FindDouble("domComplete"),
        testing::Optional(testing::DoubleEq(77.0)));
  }
}

TEST_F(DeclarativePerformanceObserverTest,
       DropsOversizedInitialBrowserNavigationFallback) {
  CreateNavigationObserver(
      GURL("https://example.com/" + std::string(700 * 1024, 'a')));
  auto* huge_observer =
      DeclarativePerformanceObserver::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(huge_observer);
  EXPECT_EQ(huge_observer->GetNavigationEntryForTesting(), nullptr);
}

}  // namespace
}  // namespace content
