// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/ukm/ukm_recorder_impl.h"

#include <algorithm>
#include <iterator>
#include <string_view>

#include "base/functional/bind.h"
#include "base/metrics/metrics_hashes.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/metrics/metrics_features.h"
#include "components/metrics/metrics_reporting_choice_service.h"
#include "components/ukm/scheme_constants.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/ukm/ukm_recorder_observer.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_entry_builder.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_recorder_impl_utils.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/ukm/report.pb.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace ukm {
namespace {

class TestUkmRecorderImpl : public UkmRecorderImpl {
 public:
  TestUkmRecorderImpl() = default;
  ~TestUkmRecorderImpl() override = default;

  using UkmRecorderImpl::AddEntry;
  using UkmRecorderImpl::RecordNavigation;
  using UkmRecorderImpl::StoreRecordingsInReport;
  using UkmRecorderImpl::UpdateSourceURL;

  bool ShouldUseMetricsConsentRestructure() const override {
    return metrics::MetricsReportingChoiceService::
        ShouldUseMetricsConsentRestructure();
  }
};

using TestEvent1 = builders::PageLoad;

const uint64_t kTestEntryHash = 1234;
const uint64_t kTestMetricsHash = 12345;
const char kTestEntryName[] = "TestEntry";
const char kTestMetrics[] = "TestMetrics";
const int32_t kWebDXFeature1 = 1;
const int32_t kWebDXFeature2 = 2;
const size_t kWebDXFeatureNumberOfFeaturesForTesting = 5;

// Builds a blank UkmEntry with given SourceId.
mojom::UkmEntryPtr BlankUkmEntry(SourceId source_id) {
  return mojom::UkmEntry::New(source_id, 0ull,
                              base::flat_map<uint64_t, int64_t>());
}

std::vector<mojom::UkmEntry*> GetDocumentCreatedEntries(
    const std::vector<mojom::UkmEntryPtr>& entries) {
  std::vector<mojom::UkmEntry*> document_created_entries;
  for (const auto& entry : entries) {
    if (entry->event_hash == builders::DocumentCreated::kEntryNameHash) {
      document_created_entries.push_back(entry.get());
    }
  }
  return document_created_entries;
}

MATCHER_P2(MatchesDownsamplingRate,
           event_hash,
           standard_rate,
           "Matches a downsampling rate stored on a UKM report") {
  return testing::ExplainMatchResult(event_hash, arg.event_hash(),
                                     result_listener) &&
         testing::ExplainMatchResult(standard_rate, arg.standard_rate(),
                                     result_listener);
}

// Helper class for testing UkmRecorderImpl observers.
class TestUkmObserver : public UkmRecorderObserver {
 public:
  explicit TestUkmObserver(UkmRecorderImpl* ukm_recorder_impl) {
    base::flat_set<uint64_t> event_hashes = {kTestEntryHash};
    ukm_recorder_impl->AddUkmRecorderObserver(event_hashes, this);
  }

  ~TestUkmObserver() override = default;

  // UkmRecorderImpl::UkmRecorderObserver override.
  void OnEntryAdded(mojom::UkmEntryPtr entry) override {
    if (stop_waiting_)
      std::move(stop_waiting_).Run();
    ASSERT_EQ(entry->event_hash, ukm_entry_->event_hash);
    ASSERT_EQ(entry->source_id, ukm_entry_->source_id);
    ASSERT_EQ(entry->metrics[kTestMetricsHash],
              ukm_entry_->metrics[kTestMetricsHash]);
  }

  void OnUpdateSourceURL(SourceId source_id,
                         const std::vector<GURL>& urls) override {
    if (stop_waiting_)
      std::move(stop_waiting_).Run();
    ASSERT_EQ(source_id_, source_id);
    ASSERT_EQ(urls_, urls);
  }

  void OnPurgeRecordingsWithUrlScheme(const std::string& url_scheme) override {
    if (stop_waiting_)
      std::move(stop_waiting_).Run();
  }

  void OnPurge() override {
    if (stop_waiting_)
      std::move(stop_waiting_).Run();
  }

  void OnUkmAllowedStateChanged(ukm::UkmConsentState consent_state) override {
    if (stop_waiting_)
      std::move(stop_waiting_).Run();

    EXPECT_EQ(expected_consent_state_, consent_state);
  }

  void OnUkmAllowedStateChanged(bool consent_state) override {
    if (stop_waiting_) {
      std::move(stop_waiting_).Run();
    }

    EXPECT_EQ(expected_bool_state_, consent_state);
  }

  void WaitOnUkmAllowedStateChanged(ukm::UkmConsentState expected_state) {
    expected_consent_state_ = expected_state;
    WaitCallback();
  }

  void WaitOnUkmAllowedStateChanged(bool expected_state) {
    expected_bool_state_ = expected_state;
    WaitCallback();
  }

  void WaitAddEntryCallback(uint64_t event_hash, mojom::UkmEntryPtr ukm_entry) {
    ukm_entry_ = std::move(ukm_entry);
    WaitCallback();
  }

  void WaitUpdateSourceURLCallback(SourceId source_id,
                                   const std::vector<GURL>& urls) {
    source_id_ = source_id;
    urls_ = urls;
    WaitCallback();
  }

  void WaitCallback() {
    base::RunLoop run_loop;
    stop_waiting_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  base::OnceClosure stop_waiting_;
  mojom::UkmEntryPtr ukm_entry_;
  SourceId source_id_;
  std::vector<GURL> urls_;
  ukm::UkmConsentState expected_consent_state_;
  bool expected_bool_state_ = false;
};

}  // namespace

TEST(UkmRecorderImplTest, IsSampledIn) {
  TestUkmRecorderImpl impl;

  for (int i = 0; i < 100; ++i) {
    // These are constant regardless of the seed, source, and event.
    EXPECT_FALSE(impl.IsSampledIn(-i, i, 0));
    EXPECT_TRUE(impl.IsSampledIn(-i, i, 1));
  }

  // These depend on the source, event, and initial seed. There's no real
  // predictability here but should see roughly 50% true and 50% false with
  // no obvious correlation and the same for every run of the test.
  impl.SetSamplingSeedForTesting(123);
  EXPECT_FALSE(impl.IsSampledIn(1, 1, 2));
  EXPECT_TRUE(impl.IsSampledIn(1, 2, 2));
  EXPECT_FALSE(impl.IsSampledIn(2, 1, 2));
  EXPECT_TRUE(impl.IsSampledIn(2, 2, 2));
  EXPECT_TRUE(impl.IsSampledIn(3, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(3, 2, 2));
  EXPECT_FALSE(impl.IsSampledIn(4, 1, 2));
  EXPECT_TRUE(impl.IsSampledIn(4, 2, 2));
  impl.SetSamplingSeedForTesting(456);
  EXPECT_TRUE(impl.IsSampledIn(1, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(1, 2, 2));
  EXPECT_TRUE(impl.IsSampledIn(2, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(2, 2, 2));
  EXPECT_FALSE(impl.IsSampledIn(3, 1, 2));
  EXPECT_TRUE(impl.IsSampledIn(3, 2, 2));
  EXPECT_TRUE(impl.IsSampledIn(4, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(4, 2, 2));
  impl.SetSamplingSeedForTesting(789);
  EXPECT_TRUE(impl.IsSampledIn(1, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(1, 2, 2));
  EXPECT_TRUE(impl.IsSampledIn(2, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(2, 2, 2));
  EXPECT_FALSE(impl.IsSampledIn(3, 1, 2));
  EXPECT_TRUE(impl.IsSampledIn(3, 2, 2));
  EXPECT_TRUE(impl.IsSampledIn(4, 1, 2));
  EXPECT_FALSE(impl.IsSampledIn(4, 2, 2));

  // Load a configuration for more detailed testing.
  std::map<std::string, std::string> params = {
      {"y.a", "3"},
      {"y.b", "y.a"},
      {"y.c", "y.a"},
  };
  impl.LoadExperimentSamplingParams(params);
  EXPECT_LT(impl.default_sampling_rate_, 0);

  // Functions under test take hashes instead of strings.
  uint64_t hash_ya = base::HashMetricName("y.a");
  uint64_t hash_yb = base::HashMetricName("y.b");
  uint64_t hash_yc = base::HashMetricName("y.c");

  // Check that the parameters are active.
  EXPECT_TRUE(impl.IsSampledIn(11, hash_ya));
  EXPECT_TRUE(impl.IsSampledIn(22, hash_ya));
  EXPECT_FALSE(impl.IsSampledIn(33, hash_ya));
  EXPECT_FALSE(impl.IsSampledIn(44, hash_ya));
  EXPECT_FALSE(impl.IsSampledIn(55, hash_ya));

  // Check that sampled in/out is the same for all three.
  for (int source = 0; source < 100; ++source) {
    bool sampled_in = impl.IsSampledIn(source, hash_ya);
    EXPECT_EQ(sampled_in, impl.IsSampledIn(source, hash_yb));
    EXPECT_EQ(sampled_in, impl.IsSampledIn(source, hash_yc));
  }
}

TEST(UkmRecorderImplTest, PurgeExtensionRecordings) {
  TestUkmRecorder recorder;
  // Enable extension sync.
  recorder.SetIsWebstoreExtensionCallback(
      base::BindRepeating([](std::string_view) { return true; }));

  // Record some sources, events, and web features.
  SourceId id1 = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  recorder.UpdateSourceURL(id1, GURL("https://www.google.ca"));
  SourceId id2 = ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  recorder.UpdateSourceURL(id2, GURL("chrome-extension://abc/manifest.json"));
  SourceId id3 = ConvertToSourceId(3, SourceIdType::NAVIGATION_ID);
  recorder.UpdateSourceURL(id3, GURL("http://www.wikipedia.org"));
  SourceId id4 = ConvertToSourceId(4, SourceIdType::NAVIGATION_ID);
  recorder.UpdateSourceURL(id4, GURL("chrome-extension://abc/index.html"));

  TestEvent1(id1).Record(&recorder);
  TestEvent1(id2).Record(&recorder);

  recorder.RecordWebDXFeatures(id3, {kWebDXFeature1},
                               kWebDXFeatureNumberOfFeaturesForTesting);
  recorder.RecordWebDXFeatures(id4, {kWebDXFeature2},
                               kWebDXFeatureNumberOfFeaturesForTesting);

  // All sources, events, and web features have been recorded.
  EXPECT_TRUE(recorder.recording_enabled(EXTENSIONS));
  EXPECT_TRUE(recorder.recording_is_continuous_);
  EXPECT_EQ(4U, recorder.sources().size());
  EXPECT_EQ(2U, recorder.entries().size());
  EXPECT_EQ(2U, recorder.webdx_features().size());

  recorder.PurgeRecordingsWithUrlScheme(kExtensionScheme);

  // Recorded sources of extension scheme and related events/web features have
  // been cleared.
  EXPECT_EQ(2U, recorder.sources().size());
  EXPECT_EQ(1U, recorder.sources().count(id1));
  EXPECT_EQ(0U, recorder.sources().count(id2));
  EXPECT_EQ(1U, recorder.sources().count(id3));
  EXPECT_EQ(0U, recorder.sources().count(id4));

  EXPECT_FALSE(recorder.recording_is_continuous_);
  EXPECT_EQ(1U, recorder.entries().size());
  EXPECT_EQ(id1, recorder.entries()[0]->source_id);

  EXPECT_EQ(1U, recorder.webdx_features().size());
  EXPECT_TRUE(recorder.webdx_features().contains(id3));

  // Recording is disabled for extensions, thus new extension URL will not be
  // recorded.
  recorder.UpdateRecording({UkmConsentType::MSBB});
  recorder.UpdateSourceURL(id4, GURL("chrome-extension://abc/index.html"));
  EXPECT_FALSE(recorder.recording_state_.Has(UkmConsentType::EXTENSIONS));
  EXPECT_EQ(2U, recorder.sources().size());
}

TEST(UkmRecorderImplTest, PurgeExtensionRecordingsInRedirectChain) {
  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB, EXTENSIONS});
  impl.SetSamplingForTesting(1);
  impl.SetIsWebstoreExtensionCallback(
      base::BindRepeating([](std::string_view) { return true; }));

  SourceId redirect_from_ext_id =
      ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  UkmSource::NavigationData redirect_from_ext_data;
  redirect_from_ext_data.urls = {GURL("chrome-extension://abc/redirect.html"),
                                 GURL("https://www.example.com/")};
  impl.RecordNavigation(redirect_from_ext_id, redirect_from_ext_data);

  SourceId https_only_id = ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  UkmSource::NavigationData https_only_data;
  https_only_data.urls = {GURL("https://www.a.com/"),
                          GURL("https://www.b.com/")};
  impl.RecordNavigation(https_only_id, https_only_data);

  TestEvent1(redirect_from_ext_id).Record(&impl);
  TestEvent1(https_only_id).Record(&impl);

  ASSERT_EQ(2u, impl.sources_for_testing().size());
  ASSERT_EQ(2u, impl.entries_for_testing().size());

  impl.PurgeRecordingsWithUrlScheme(kExtensionScheme);

  EXPECT_EQ(1u, impl.sources_for_testing().size());
  EXPECT_FALSE(impl.sources_for_testing().contains(redirect_from_ext_id));
  EXPECT_TRUE(impl.sources_for_testing().contains(https_only_id));

  ASSERT_EQ(1u, impl.entries_for_testing().size());
  EXPECT_EQ(https_only_id, impl.entries_for_testing()[0]->source_id);
}

TEST(UkmRecorderImplTest, WebApkSourceUrl) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  GURL url("https://example_url.com/manifest.json");
  SourceId id =
      UkmRecorderImpl::GetSourceIdFromScopeImpl(url, SourceIdType::WEBAPK_ID);

  ASSERT_NE(kInvalidSourceId, id);

  const auto& sources = test_ukm_recorder.GetSources();
  ASSERT_EQ(1ul, sources.size());
  auto it = sources.find(id);
  ASSERT_NE(sources.end(), it);
  EXPECT_EQ(url, it->second->url());
  EXPECT_EQ(1u, it->second->urls().size());
  EXPECT_EQ(SourceIdType::WEBAPK_ID, GetSourceIdType(id));
}

TEST(UkmRecorderImplTest, PaymentAppScopeUrl) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  GURL url("https://bobpay.com");
  SourceId id = UkmRecorderImpl::GetSourceIdFromScopeImpl(
      url, SourceIdType::PAYMENT_APP_ID);

  ASSERT_NE(kInvalidSourceId, id);

  const auto& sources = test_ukm_recorder.GetSources();
  ASSERT_EQ(1ul, sources.size());
  auto it = sources.find(id);
  ASSERT_NE(sources.end(), it);
  EXPECT_EQ(url, it->second->url());
  EXPECT_EQ(1u, it->second->urls().size());
  EXPECT_EQ(SourceIdType::PAYMENT_APP_ID, GetSourceIdType(id));
}

TEST(UkmRecorderImplTest, WebIdentityScopeUrl) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  GURL url("https://idp.com");
  SourceId id = UkmRecorderImpl::GetSourceIdFromScopeImpl(
      url, SourceIdType::WEB_IDENTITY_ID);

  ASSERT_NE(kInvalidSourceId, id);

  const auto& sources = test_ukm_recorder.GetSources();
  ASSERT_EQ(1ul, sources.size());
  auto it = sources.find(id);
  ASSERT_NE(sources.end(), it);
  EXPECT_EQ(url, it->second->url());
  EXPECT_EQ(1u, it->second->urls().size());
  EXPECT_EQ(SourceIdType::WEB_IDENTITY_ID, GetSourceIdType(id));
}

// A test version of TestAutoSetUkmRecorder that overrides the GetDecodeMap()
// method to return a mock `decode_map`.
class TestAutoSetUkmRecorderWithMockEntries : public TestAutoSetUkmRecorder {
 public:
  const builders::DecodeMap& GetDecodeMap() const override {
    return decode_map_;
  }

 private:
  builders::DecodeMap decode_map_ = {
      {kTestEntryHash,
       {kTestEntryName,
        {
            {kTestMetricsHash, kTestMetrics},
        }}},
  };
};

// Tests that UkmRecorderObserver is notified on a new UKM entry.
TEST(UkmRecorderImplTest, ObserverNotifiedOnNewEntry) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorderWithMockEntries test_ukm_recorder;
  TestUkmObserver test_observer(&test_ukm_recorder);

  auto entry = mojom::UkmEntry::New();
  entry->event_hash = kTestEntryHash;
  entry->source_id = 345;
  entry->metrics[kTestMetricsHash] = 10;
  test_ukm_recorder.AddEntry(entry->Clone());
  test_observer.WaitAddEntryCallback(kTestEntryHash, std::move(entry));
}

// Tests that UkmRecorderObserver is notified on source URL updates.
TEST(UkmRecorderImplTest, ObserverNotifiedOnSourceURLUpdate) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  TestUkmObserver test_observer(&test_ukm_recorder);
  uint64_t source_id = 345;

  GURL url("http://abc.com");
  std::vector<GURL> urls;
  urls.emplace_back(url);
  test_ukm_recorder.UpdateSourceURL(source_id, url);
  test_observer.WaitUpdateSourceURLCallback(source_id, urls);
}

// Tests that UkmRecorderObserver is notified on source URL updates.
TEST(UkmRecorderImplTest, ObserverNotifiedWhenNotRecording) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  TestUkmObserver test_observer(&test_ukm_recorder);
  test_ukm_recorder.DisableRecording();

  GURL url("http://abc.com");
  std::vector<GURL> urls;
  urls.emplace_back(url);

  // Updating source should notify observers when recording is disabled.
  uint64_t source_id1 = 345;
  test_ukm_recorder.UpdateSourceURL(source_id1, url);
  test_observer.WaitUpdateSourceURLCallback(source_id1, urls);

  // Updating app URLs should notify observers when recording is disabled.
  uint64_t source_id2 = 12;
  test_ukm_recorder.UpdateAppURL(source_id2, url, AppType::kPWA);
  test_observer.WaitUpdateSourceURLCallback(source_id2, urls);

  // Recording navigation data should notify observers when recording is
  // disabled.
  SourceId source_id3 = ConvertToSourceId(15, SourceIdType::NAVIGATION_ID);
  UkmSource::NavigationData data;
  data.urls.push_back(url);
  data.urls.emplace_back("https://bcd.com");
  test_ukm_recorder.RecordNavigation(source_id3, data);
  test_observer.WaitUpdateSourceURLCallback(source_id3, data.urls);
}

// Tests that UkmRecorderObserver is notified on purge.
TEST(UkmRecorderImplTest, ObserverNotifiedOnPurge) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  TestUkmObserver test_observer(&test_ukm_recorder);

  test_ukm_recorder.PurgeRecordingsWithUrlScheme(kExtensionScheme);
  test_observer.WaitCallback();

  test_ukm_recorder.Purge();
  test_observer.WaitCallback();
}

TEST(UkmRecorderImplTest, ObserverNotifiedOnUkmAllowedStateChanged) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  TestUkmObserver test_observer(&test_ukm_recorder);

  // Test UkmConsentState overload.
  test_ukm_recorder.OnUkmAllowedStateChanged(ukm::UkmConsentState());
  test_observer.WaitOnUkmAllowedStateChanged(ukm::UkmConsentState());

  test_ukm_recorder.OnUkmAllowedStateChanged(ukm::UkmConsentState::All());
  test_observer.WaitOnUkmAllowedStateChanged(ukm::UkmConsentState::All());

  // Test bool overload.
  test_ukm_recorder.OnUkmAllowedStateChanged(false);
  test_observer.WaitOnUkmAllowedStateChanged(false);

  test_ukm_recorder.OnUkmAllowedStateChanged(true);
  test_observer.WaitOnUkmAllowedStateChanged(true);
}

// Tests that adding and removing observers work as expected.
TEST(UkmRecorderImplTest, AddRemoveObserver) {
  base::test::TaskEnvironment env;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  // Adding 3 observers, the first 2 oberserve the same event
  // while the last one observes a different event.
  UkmRecorderObserver obs1, obs2, obs3;
  base::flat_set<uint64_t> events1 = {123};
  test_ukm_recorder.AddUkmRecorderObserver(events1, &obs1);
  test_ukm_recorder.AddUkmRecorderObserver(events1, &obs2);
  base::flat_set<uint64_t> events2 = {345};
  test_ukm_recorder.AddUkmRecorderObserver(events2, &obs3);

  // Remove the first observer.
  test_ukm_recorder.RemoveUkmRecorderObserver(&obs1);
  {
    base::AutoLock auto_lock(test_ukm_recorder.lock_);
    ASSERT_FALSE(test_ukm_recorder.observers_.empty());
    // There are still 2 separate events being observed, each
    // has one observer now.
    ASSERT_NE(test_ukm_recorder.observers_.find(events1),
              test_ukm_recorder.observers_.end());
    ASSERT_NE(test_ukm_recorder.observers_.find(events2),
              test_ukm_recorder.observers_.end());
  }
  // Removing the 2nd observer.
  test_ukm_recorder.RemoveUkmRecorderObserver(&obs2);
  {
    base::AutoLock auto_lock(test_ukm_recorder.lock_);
    // Only the 2nd event is being observed now, the first
    // event should be removed from the observers map.
    ASSERT_EQ(test_ukm_recorder.observers_.find(events1),
              test_ukm_recorder.observers_.end());
    ASSERT_NE(test_ukm_recorder.observers_.find(events2),
              test_ukm_recorder.observers_.end());
  }
  // Removing the last observer should clear the observer map.
  test_ukm_recorder.RemoveUkmRecorderObserver(&obs3);
  {
    base::AutoLock auto_lock(test_ukm_recorder.lock_);
    ASSERT_TRUE(test_ukm_recorder.observers_.empty());
  }
}

TEST(UkmRecorderImplTest, VerifyShouldDropEntry) {
  TestUkmRecorderImpl impl;

  // Enable Recording, if recording was disabled everything
  // would be dropped.
  impl.EnableRecording();

  auto msbb_entry =
      BlankUkmEntry(ConvertToSourceId(1, SourceIdType::NAVIGATION_ID));
  auto app_entry = BlankUkmEntry(ConvertToSourceId(1, SourceIdType::APP_ID));

  // Neither MSBB nor App-Sync is consented too, both will be dropped.
  EXPECT_TRUE(impl.ShouldDropEntryForTesting(msbb_entry.get()));
  EXPECT_TRUE(impl.ShouldDropEntryForTesting(app_entry.get()));

  // Update service with MSBB consent.
  impl.UpdateRecording({MSBB});
  EXPECT_FALSE(impl.ShouldDropEntryForTesting(msbb_entry.get()));
  EXPECT_TRUE(impl.ShouldDropEntryForTesting(app_entry.get()));

  // Update service with App-sync consent as well.
  impl.UpdateRecording({MSBB, APPS});
  EXPECT_FALSE(impl.ShouldDropEntryForTesting(msbb_entry.get()));
  EXPECT_FALSE(impl.ShouldDropEntryForTesting(app_entry.get()));

  // Update service with only App-sync consent.
  // Only applicable to ASH builds but will not affect the test.
  impl.UpdateRecording({APPS});
  EXPECT_TRUE(impl.ShouldDropEntryForTesting(msbb_entry.get()));
  EXPECT_FALSE(impl.ShouldDropEntryForTesting(app_entry.get()));

  // Disabling recording will supersede any consent state.
  impl.UpdateRecording({MSBB, APPS});
  impl.DisableRecording();
  EXPECT_TRUE(impl.ShouldDropEntryForTesting(msbb_entry.get()));
  EXPECT_TRUE(impl.ShouldDropEntryForTesting(app_entry.get()));
}

TEST(UkmRecorderImplTest, AppSchemesRequireAppsConsent) {
  TestUkmRecorderImpl impl;
  impl.UpdateRecording({MSBB});

  const GURL kWebUrl("https://example.com/");
  const GURL kAppUrl("app://play/abcdefghijklmnopqrstuvwxyzabcdef/");
  const GURL kIsolatedAppUrl(
      "isolated-app://"
      "pl2ctdpnkf7ltse22mpjdb376etd3ydo7s72lgspuopgzcwl5tkqaaic/");
  // app:// URLs are only supported for APP_ID sources.
  const SourceId app_id = ConvertToSourceId(1, SourceIdType::APP_ID);
  const SourceId isolated_app_id = ConvertToSourceId(2, SourceIdType::DEFAULT);
  const SourceId navigation_id =
      ConvertToSourceId(3, SourceIdType::NAVIGATION_ID);
  const SourceId isolated_app_navigation_id =
      ConvertToSourceId(4, SourceIdType::NAVIGATION_ID);

  {
    base::HistogramTester histogram_tester;

    // Without APPS consent, app:// and isolated-app:// URLs are dropped, the
    // latter even for source types that only require MSBB consent.
    impl.UpdateSourceURL(app_id, kAppUrl);
    impl.UpdateSourceURL(isolated_app_id, kIsolatedAppUrl);
    EXPECT_TRUE(impl.sources().empty());

    // isolated-app:// redirect hops are stripped from navigations.
    UkmSource::NavigationData navigation_data;
    navigation_data.urls = {kIsolatedAppUrl, kWebUrl};
    impl.RecordNavigation(navigation_id, navigation_data);
    ASSERT_TRUE(impl.sources().contains(navigation_id));
    EXPECT_THAT(impl.sources().at(navigation_id)->urls(),
                testing::ElementsAre(kWebUrl));

    // Navigations landing on an isolated-app:// URL are dropped.
    UkmSource::NavigationData isolated_app_navigation_data;
    isolated_app_navigation_data.urls = {kWebUrl, kIsolatedAppUrl};
    impl.RecordNavigation(isolated_app_navigation_id,
                          isolated_app_navigation_data);
    EXPECT_FALSE(impl.sources().contains(isolated_app_navigation_id));

    histogram_tester.ExpectUniqueSample(
        "UKM.Sources.Dropped", DroppedDataReason::APPS_CONSENT_DISABLED, 3);
  }

  // With APPS consent, app:// and isolated-app:// URLs are kept.
  impl.UpdateRecording({MSBB, APPS});
  impl.UpdateSourceURL(app_id, kAppUrl);
  impl.UpdateSourceURL(isolated_app_id, kIsolatedAppUrl);
  ASSERT_TRUE(impl.sources().contains(app_id));
  EXPECT_EQ(kAppUrl, impl.sources().at(app_id)->url());
  ASSERT_TRUE(impl.sources().contains(isolated_app_id));
  EXPECT_EQ(kIsolatedAppUrl, impl.sources().at(isolated_app_id)->url());
}

TEST(UkmRecorderImplTest, AppSchemesWithConsentRestructure) {
  base::test::ScopedFeatureList feature_list(
      metrics::features::kRestructureMetricsConsentSettings);
  TestUkmRecorderImpl impl;
  // Consent types are ignored with the consent restructure, so enabling
  // recording is enough to record isolated-app:// URLs.
  impl.EnableRecording();

  const GURL kIsolatedAppUrl(
      "isolated-app://"
      "pl2ctdpnkf7ltse22mpjdb376etd3ydo7s72lgspuopgzcwl5tkqaaic/");
  const SourceId isolated_app_id = ConvertToSourceId(1, SourceIdType::DEFAULT);
  impl.UpdateSourceURL(isolated_app_id, kIsolatedAppUrl);
  ASSERT_TRUE(impl.sources().contains(isolated_app_id));
  EXPECT_EQ(kIsolatedAppUrl, impl.sources().at(isolated_app_id)->url());
}

TEST(UkmRecorderImplTest, WebDXFeaturesConsent) {
  TestUkmRecorderImpl impl;

  // Enable recording and set no sampling (1-in-1).
  impl.EnableRecording();
  impl.SetWebDXFeaturesSamplingForTesting(/*rate=*/1);

  const SourceId kMsbbSourceId =
      ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  const SourceId kAppsSourceId = ConvertToSourceId(1, SourceIdType::APP_ID);

  // Although recording is enabled, neither MSBB nor app-sync are consented to,
  // so no web features should be recorded.
  impl.RecordWebDXFeatures(kMsbbSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kAppsSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 0u);

  // Consent to MSBB only. Only MSBB-related web features should be recorded.
  impl.UpdateRecording({MSBB});
  impl.RecordWebDXFeatures(kMsbbSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kAppsSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 1u);
  EXPECT_TRUE(impl.webdx_features().contains(kMsbbSourceId));
  impl.webdx_features().clear();

  // Consent to app-sync only. Only app-related related web features should be
  // recorded.
  impl.UpdateRecording({APPS});
  impl.RecordWebDXFeatures(kMsbbSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kAppsSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 1u);
  EXPECT_TRUE(impl.webdx_features().contains(kAppsSourceId));
  impl.webdx_features().clear();

  // Consent to both MSBB and app-sync. Both MSBB and app related web features
  // should be recorded.
  impl.UpdateRecording({MSBB, APPS});
  impl.RecordWebDXFeatures(kMsbbSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kAppsSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 2u);
  EXPECT_TRUE(impl.webdx_features().contains(kMsbbSourceId));
  EXPECT_TRUE(impl.webdx_features().contains(kAppsSourceId));
  impl.webdx_features().clear();

  // Disable recording altogether. No web features should be recorded.
  impl.DisableRecording();
  impl.RecordWebDXFeatures(kMsbbSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kAppsSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 0u);
}

TEST(UkmRecorderImplTest, WebDXFeaturesSampling) {
  TestUkmRecorderImpl impl;

  // Enable recording, consent to MSBB, and set 1-in-2 sampling.
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  const int downsampling_rate = 2;
  impl.SetWebDXFeaturesSamplingForTesting(downsampling_rate);
  impl.SetSamplingSeedForTesting(0);

  // Create a sampled-in source and sampled-out source. Note that generally,
  // whether a source is sampled-in or sampled-out is "random". These are
  // handpicked source IDs that are known to be sampled-in/out in advance.
  const SourceId kSampledInSourceId =
      ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  const SourceId kSampledOutSourceId =
      ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);

  impl.RecordWebDXFeatures(kSampledInSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kSampledOutSourceId, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 1u);
  EXPECT_TRUE(impl.webdx_features().contains(kSampledInSourceId));
  EXPECT_FALSE(impl.webdx_features().contains(kSampledOutSourceId));

  // Verify that being sampled-in or sampled-out is consistent across calls.
  // I.e., if a source is sampled-in, then all calls recording web features to
  // it will go through. Similarly, if a source is sampled-out, then all calls
  // recording web features to it will be no-ops. In other words, it's all or
  // nothing.
  impl.RecordWebDXFeatures(kSampledInSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  impl.RecordWebDXFeatures(kSampledOutSourceId, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 1u);
  ASSERT_TRUE(impl.webdx_features().contains(kSampledInSourceId));
  EXPECT_TRUE(
      impl.webdx_features().at(kSampledInSourceId).Contains(kWebDXFeature1));
  EXPECT_TRUE(
      impl.webdx_features().at(kSampledInSourceId).Contains(kWebDXFeature2));
  EXPECT_FALSE(impl.webdx_features().contains(kSampledOutSourceId));

  // Verify that the downsampling rate for web feature is populated on the
  // report alongside the recorded web features.
  Report report;
  impl.StoreRecordingsInReport(&report);

  EXPECT_THAT(report.downsampling_rates(),
              testing::Contains(MatchesDownsamplingRate(
                  base::HashMetricName(kWebFeatureSamplingKeyword),
                  downsampling_rate)));
}

TEST(UkmRecorderImplTest, WebDXFeaturesMaxLimit) {
  TestUkmRecorderImpl impl;
  base::HistogramTester histogram_tester;

  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  impl.SetWebDXFeaturesSamplingForTesting(1);

  const size_t max_sources = impl.max_sources_;
  ASSERT_GT(max_sources, 1u);

  // Fill up to `max_sources_`, including an empty feature set (empty sets are
  // preserved so server-side aggregation can count total page loads).
  const SourceId first_source_id =
      ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  impl.RecordWebDXFeatures(first_source_id, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  const SourceId empty_source_id =
      ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  impl.RecordWebDXFeatures(empty_source_id, {},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  for (size_t i = 3; i <= max_sources; ++i) {
    impl.RecordWebDXFeatures(ConvertToSourceId(i, SourceIdType::NAVIGATION_ID),
                             {kWebDXFeature1},
                             kWebDXFeatureNumberOfFeaturesForTesting);
  }
  EXPECT_EQ(impl.webdx_features().size(), max_sources);
  EXPECT_TRUE(impl.webdx_features().contains(empty_source_id));
  histogram_tester.ExpectTotalCount("UKM.WebDXFeatureSets.Dropped", 0);

  // New sources beyond `max_sources_` (non-empty or empty) are dropped with
  // MAX_HIT.
  const SourceId overflow_source_id =
      ConvertToSourceId(max_sources + 1, SourceIdType::NAVIGATION_ID);
  impl.RecordWebDXFeatures(overflow_source_id, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  const SourceId overflow_empty_source_id =
      ConvertToSourceId(max_sources + 2, SourceIdType::NAVIGATION_ID);
  impl.RecordWebDXFeatures(overflow_empty_source_id, {},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), max_sources);
  EXPECT_FALSE(impl.webdx_features().contains(overflow_source_id));
  EXPECT_FALSE(impl.webdx_features().contains(overflow_empty_source_id));
  histogram_tester.ExpectUniqueSample("UKM.WebDXFeatureSets.Dropped",
                                      DroppedDataReason::MAX_HIT, 2);

  // Updating an already-recorded source at capacity still succeeds without
  // growing the map or emitting a drop.
  impl.RecordWebDXFeatures(first_source_id, {kWebDXFeature2},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), max_sources);
  EXPECT_TRUE(
      impl.webdx_features().at(first_source_id).Contains(kWebDXFeature1));
  EXPECT_TRUE(
      impl.webdx_features().at(first_source_id).Contains(kWebDXFeature2));
  histogram_tester.ExpectUniqueSample("UKM.WebDXFeatureSets.Dropped",
                                      DroppedDataReason::MAX_HIT, 2);

  // After storing recordings in a report, new sources can be recorded again.
  Report report;
  impl.StoreRecordingsInReport(&report);
  EXPECT_EQ(static_cast<size_t>(report.web_features_size()), max_sources);
  EXPECT_TRUE(impl.webdx_features().empty());

  impl.RecordWebDXFeatures(overflow_source_id, {kWebDXFeature1},
                           kWebDXFeatureNumberOfFeaturesForTesting);
  EXPECT_EQ(impl.webdx_features().size(), 1u);
  EXPECT_TRUE(impl.webdx_features().contains(overflow_source_id));
}

TEST(UkmRecorderImplTest, GetDocumentToNavigationUrlsMap) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  impl.SetSamplingForTesting(1);  // Sample everything in.

  SourceId subframe_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  SourceId main_frame_navigation_id =
      ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  GURL main_frame_url("https://example.com");

  // Record the URL for the main frame's navigation ID.
  impl.UpdateSourceURL(main_frame_navigation_id, main_frame_url);

  // Record the URL for the subframe's navigation ID.
  impl.UpdateSourceURL(subframe_id, GURL("https://subframe.com"));

  // Record a subframe DocumentCreated event.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::DocumentCreated::kEntryNameHash;
    entry->metrics[builders::DocumentCreated::kIsMainFrameNameHash] = 0;
    entry->metrics[builders::DocumentCreated::kNavigationSourceIdNameHash] =
        main_frame_navigation_id;
    impl.AddEntry(std::move(entry));
  }

  auto url_map = impl.GetDocumentToNavigationUrlsMap(
      GetDocumentCreatedEntries(impl.entries()));
  EXPECT_EQ(1u, url_map.size());
  EXPECT_EQ(1u, url_map[subframe_id].size());
  EXPECT_EQ(main_frame_url, url_map[subframe_id][0]);

  // Record a dummy entry for the subframe so it's not discarded.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::PageLoad::kEntryNameHash;
    impl.AddEntry(std::move(entry));
  }

  // Verify that the Source in the report is included and has resolved_urls.
  Report report;
  impl.StoreRecordingsInReport(&report);

  bool found_subframe_source = false;
  for (const auto& source : report.sources()) {
    if (source.id() == subframe_id) {
      found_subframe_source = true;
      EXPECT_EQ(1, source.resolved_urls_size());
      EXPECT_EQ(main_frame_url.spec(), source.resolved_urls(0).url());
    }
  }
  EXPECT_TRUE(found_subframe_source);
}

TEST(UkmRecorderImplTest,
     GetDocumentToNavigationUrlsMap_MissingSubframeSource) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  impl.SetSamplingForTesting(1);  // Sample everything in.

  SourceId subframe_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  SourceId main_frame_navigation_id =
      ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  GURL main_frame_url("https://example.com");

  // Record the URL for the main frame's navigation ID.
  impl.UpdateSourceURL(main_frame_navigation_id, main_frame_url);

  // NOT recording the URL for the subframe's navigation ID.
  // impl.UpdateSourceURL(subframe_id, GURL("https://subframe.com"));

  // Record a subframe DocumentCreated event.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::DocumentCreated::kEntryNameHash;
    entry->metrics[builders::DocumentCreated::kIsMainFrameNameHash] = 0;
    entry->metrics[builders::DocumentCreated::kNavigationSourceIdNameHash] =
        main_frame_navigation_id;
    impl.AddEntry(std::move(entry));
  }

  auto url_map = impl.GetDocumentToNavigationUrlsMap(
      GetDocumentCreatedEntries(impl.entries()));
  EXPECT_EQ(1u, url_map.size());
  EXPECT_EQ(1u, url_map[subframe_id].size());
  EXPECT_EQ(main_frame_url, url_map[subframe_id][0]);

  // Record a dummy entry for the subframe so it's not discarded.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::PageLoad::kEntryNameHash;
    impl.AddEntry(std::move(entry));
  }

  // Verify that the Source in the report is included and has resolved_urls.
  Report report;
  impl.StoreRecordingsInReport(&report);

  bool found_subframe_source = false;
  for (const auto& source : report.sources()) {
    if (source.id() == subframe_id) {
      found_subframe_source = true;
      EXPECT_EQ(0, source.urls_size());
      EXPECT_EQ(1, source.resolved_urls_size());
      EXPECT_EQ(main_frame_url.spec(), source.resolved_urls(0).url());
    }
  }
  EXPECT_TRUE(found_subframe_source);
}

TEST(UkmRecorderImplTest, GetDocumentToNavigationUrlsMap_Redirect) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  impl.SetSamplingForTesting(1);  // Sample everything in.

  SourceId subframe_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  SourceId main_frame_navigation_id =
      ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  GURL main_frame_url1("https://google.com");
  GURL main_frame_url2("https://example.com");

  // Record URLs for the main frame's navigation ID (redirect).
  UkmSource::NavigationData data;
  data.urls = {main_frame_url1, main_frame_url2};
  impl.RecordNavigation(main_frame_navigation_id, data);

  EXPECT_EQ(2u, impl.sources().at(main_frame_navigation_id)->urls().size());

  // Record a subframe DocumentCreated event.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::DocumentCreated::kEntryNameHash;
    entry->metrics[builders::DocumentCreated::kNavigationSourceIdNameHash] =
        main_frame_navigation_id;
    impl.AddEntry(std::move(entry));
  }

  EXPECT_EQ(1u, impl.entries().size());

  auto url_map = impl.GetDocumentToNavigationUrlsMap(
      GetDocumentCreatedEntries(impl.entries()));
  EXPECT_EQ(1u, url_map.size());
  EXPECT_EQ(2u, url_map[subframe_id].size());
  EXPECT_EQ(main_frame_url1, url_map[subframe_id][0]);
  EXPECT_EQ(main_frame_url2, url_map[subframe_id][1]);

  // Record a dummy entry for the subframe so it's not discarded.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::PageLoad::kEntryNameHash;
    impl.AddEntry(std::move(entry));
  }

  // Verify that the Source in the report is included and has multiple
  // resolved_urls.
  Report report;
  impl.StoreRecordingsInReport(&report);

  bool found_subframe_source = false;
  for (const auto& source : report.sources()) {
    if (source.id() == subframe_id) {
      found_subframe_source = true;
      EXPECT_EQ(0, source.urls_size());
      EXPECT_EQ(2, source.resolved_urls_size());
      EXPECT_EQ(main_frame_url1.spec(), source.resolved_urls(0).url());
      EXPECT_EQ(main_frame_url2.spec(), source.resolved_urls(1).url());
    }
  }
  EXPECT_TRUE(found_subframe_source);
}

TEST(UkmRecorderImplTest, DocumentCreatedNotSerialized) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  impl.SetSamplingForTesting(1);  // Sample everything in.

  SourceId subframe_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  SourceId main_frame_navigation_id =
      ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  GURL main_frame_url("https://example.com");

  // Record the URL for the main frame's navigation ID.
  impl.UpdateSourceURL(main_frame_navigation_id, main_frame_url);

  // Record a subframe DocumentCreated event.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::DocumentCreated::kEntryNameHash;
    entry->metrics[builders::DocumentCreated::kNavigationSourceIdNameHash] =
        main_frame_navigation_id;
    impl.AddEntry(std::move(entry));
  }

  // Record a PageLoad entry for the subframe.
  {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = subframe_id;
    entry->event_hash = builders::PageLoad::kEntryNameHash;
    impl.AddEntry(std::move(entry));
  }

  // Verify that only PageLoad is in the report, and DocumentCreated is skipped.
  Report report;
  impl.StoreRecordingsInReport(&report);

  EXPECT_EQ(1, report.entries_size());
  EXPECT_EQ(builders::PageLoad::kEntryNameHash, report.entries(0).event_hash());
}

TEST(UkmRecorderImplTest, StoreDownsamplingParametersInReport) {
  struct TestUkmRecorder : public TestUkmRecorderImpl {
    TestUkmRecorder() {
      // Stub event names to pass HasUnknownMetrics check.
      decode_map_ = {
          {base::HashMetricName("My.Event"), {"My.Event", {}}},
          {base::HashMetricName("My.OtherEvent"), {"My.OtherEvent", {}}},
          {base::HashMetricName("My.UnusedEvent"), {"My.UnusedEvent", {}}},
      };
    }
    const builders::DecodeMap& GetDecodeMap() const override {
      return decode_map_;
    }
    builders::DecodeMap decode_map_;
  };

  TestUkmRecorder impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});

  impl.SetSamplingForTesting(1);
  impl.SetWebDXFeaturesSamplingForTesting(2);

  // Record sample events.
  SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);

  auto entry1 = mojom::UkmEntry::New();
  entry1->event_hash = base::HashMetricName("My.Event");
  entry1->source_id = source_id;
  impl.AddEntry(std::move(entry1));

  auto entry2 = mojom::UkmEntry::New();
  entry2->event_hash = base::HashMetricName("My.OtherEvent");
  entry2->source_id = source_id;
  impl.AddEntry(std::move(entry2));

  // Manually configure some rates to verify the rates in the report will match.
  impl.event_sampling_rates_[base::HashMetricName("My.Event")] = 30;
  impl.event_sampling_master_[base::HashMetricName("My.OtherEvent")] =
      base::HashMetricName("My.Event");
  impl.event_sampling_rates_[base::HashMetricName("My.UnusedEvent")] = 40;

  Report report;
  impl.StoreRecordingsInReport(&report);

  // Expects 2 downsampling rates for the default and WebDX, which should always
  // be present; and 2 more for the two recorded event types.
  EXPECT_EQ(report.downsampling_rates().size(), 2 + 2);
  EXPECT_THAT(report.downsampling_rates(),
              testing::Contains(MatchesDownsamplingRate(
                  base::HashMetricName("_default_sampling"), 1)));
  EXPECT_THAT(report.downsampling_rates(),
              testing::Contains(MatchesDownsamplingRate(
                  base::HashMetricName(kWebFeatureSamplingKeyword), 2)));
  // Rate for "My.UnusedEvent" is skipped since the report doesn't have any
  // such event type.
  EXPECT_THAT(report.downsampling_rates(),
              testing::Contains(MatchesDownsamplingRate(
                  base::HashMetricName("My.Event"), 30)));
  EXPECT_THAT(report.downsampling_rates(),
              testing::Contains(MatchesDownsamplingRate(
                  base::HashMetricName("My.OtherEvent"), 30)));
}

TEST(UkmRecorderImplTest, PruneOldSources) {
  struct SourceSpec {
    int64_t raw_id;
    int created_at_sec;
  };
  struct TestCase {
    const char* name;
    const char* max_kept_sources;
    std::vector<SourceSpec> sources;
    int flush_at_sec;
    int expected_age_sec;
    std::vector<int64_t> expected_kept_raw_ids;  // In ascending SourceId order.
  };

  const GURL kUrl("https://example.com/");
  const std::vector<TestCase> kCases = {
      {"Empty", "3", {}, 0, 0, {}},
      {"BelowLimit", "3", {{1, 0}, {2, 10}}, 20, 0, {1, 2}},
      {"AtLimit", "3", {{1, 0}, {2, 10}, {3, 20}}, 30, 0, {1, 2, 3}},
      // K = 7 > M / 2 = 5 with non-monotonic IDs; newest pruned is 80 @ 60s.
      {"MajorityUnsorted",
       "3",
       {{50, 0},
        {10, 10},
        {90, 20},
        {30, 30},
        {70, 40},
        {20, 50},
        {80, 60},
        {40, 70},
        {60, 80},
        {100, 90}},
       95,
       35,
       {40, 60, 100}},
      // K = 2 < M / 2 = 3 with descending IDs; newest pruned is 50 @ 10s.
      {"MinorityDescending",
       "4",
       {{60, 0}, {50, 10}, {40, 20}, {30, 30}, {20, 40}, {10, 50}},
       57,
       47,
       {10, 20, 30, 40}},
      // K = 1; single oldest is 30 @ 0s.
      {"PruneOne",
       "4",
       {{30, 0}, {10, 10}, {50, 20}, {20, 30}, {40, 40}},
       45,
       45,
       {10, 20, 40, 50}},
      // K = M - 1; newest pruned is 20 @ 30s, keeps only 40 @ 40s.
      {"KeepOne",
       "1",
       {{30, 0}, {10, 10}, {50, 20}, {20, 30}, {40, 40}},
       45,
       15,
       {40}},
      // MaxKeptSources = 0; prunes all, newest pruned is 20 @ 20s.
      {"PruneAll", "0", {{30, 0}, {10, 10}, {20, 20}}, 32, 12, {}},
      // Duplicate creation_time straddling K - 1 breaks ties by SourceId:
      // 50@0s and {20, 30}@10s evicted; 40@10s and 10@20s kept.
      {"DuplicateTimestampsTieBreak",
       "2",
       {{50, 0}, {40, 10}, {20, 10}, {30, 10}, {10, 20}},
       25,
       15,
       {10, 40}},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(tc.name);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kUkmFeature, {{"MaxKeptSources", tc.max_kept_sources}});
    base::test::TaskEnvironment task_environment(
        base::test::TaskEnvironment::TimeSource::MOCK_TIME);

    TestUkmRecorderImpl impl;
    impl.EnableRecording();
    impl.UpdateRecording({MSBB});

    int elapsed_sec = 0;
    for (const auto& src : tc.sources) {
      ASSERT_GE(src.created_at_sec, elapsed_sec);
      if (src.created_at_sec > elapsed_sec) {
        task_environment.FastForwardBy(
            base::Seconds(src.created_at_sec - elapsed_sec));
        elapsed_sec = src.created_at_sec;
      }
      impl.UpdateSourceURL(
          ConvertToSourceId(src.raw_id, SourceIdType::NAVIGATION_ID), kUrl);
    }
    ASSERT_GE(tc.flush_at_sec, elapsed_sec);
    if (tc.flush_at_sec > elapsed_sec) {
      task_environment.FastForwardBy(
          base::Seconds(tc.flush_at_sec - elapsed_sec));
    }

    Report report;
    impl.StoreRecordingsInReport(&report);

    EXPECT_EQ(static_cast<int>(tc.sources.size()), report.sources_size());
    EXPECT_EQ(static_cast<int>(tc.expected_kept_raw_ids.size()),
              report.source_counts().deferred_sources());
    EXPECT_EQ(tc.expected_age_sec,
              report.source_counts().pruned_sources_age_seconds());
    std::vector<SourceId> expected_kept_ids;
    for (int64_t raw_id : tc.expected_kept_raw_ids) {
      expected_kept_ids.push_back(
          ConvertToSourceId(raw_id, SourceIdType::NAVIGATION_ID));
    }
    std::vector<SourceId> actual_kept_ids;
    for (const auto& [id, _] : impl.sources_for_testing()) {
      actual_kept_ids.push_back(id);
    }
    EXPECT_EQ(expected_kept_ids, actual_kept_ids);
  }
}

TEST(UkmRecorderImplTest,
     PruneOldSourcesNegativeMaxKeptSourcesFallsBackToDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kUkmFeature,
                                                  {{"MaxKeptSources", "-1"}});
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});

  const GURL kUrl("https://example.com/");
  for (int i = 1; i <= 105; ++i) {
    impl.UpdateSourceURL(ConvertToSourceId(i, SourceIdType::NAVIGATION_ID),
                         kUrl);
    task_environment.FastForwardBy(base::Seconds(1));
  }

  // Negative MaxKeptSources is rejected by FeatureParam<size_t>, falling back
  // to the default of 100 (evicting the 5 oldest; newest pruned is #5 at t=4s,
  // flush at t=105s -> age 101s).
  Report report;
  impl.StoreRecordingsInReport(&report);
  EXPECT_EQ(100, report.source_counts().deferred_sources());
  EXPECT_EQ(101, report.source_counts().pruned_sources_age_seconds());
  EXPECT_EQ(100u, impl.sources_for_testing().size());
  EXPECT_FALSE(impl.sources_for_testing().contains(
      ConvertToSourceId(5, SourceIdType::NAVIGATION_ID)));
  EXPECT_TRUE(impl.sources_for_testing().contains(
      ConvertToSourceId(6, SourceIdType::NAVIGATION_ID)));
}

TEST(UkmRecorderImplTest, SerializedCountFCPHistogram) {
  base::test::TaskEnvironment task_environment;
  base::HistogramTester histogram_tester;

  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});
  impl.SetSamplingForTesting(1);

  const SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  impl.UpdateSourceURL(source_id, GURL("https://example.com/"));

  auto add_entry = [&](SourceId id, uint64_t event_hash, uint64_t metric_hash,
                       int64_t value) {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = id;
    entry->event_hash = event_hash;
    entry->metrics[metric_hash] = value;
    impl.AddEntry(std::move(entry));
  };

  // Two PageLoad entries with FCP, one without FCP.
  add_entry(
      source_id, builders::PageLoad::kEntryNameHash,
      builders::PageLoad::kPaintTiming_NavigationToFirstContentfulPaintNameHash,
      100);
  add_entry(
      source_id, builders::PageLoad::kEntryNameHash,
      builders::PageLoad::kPaintTiming_NavigationToFirstContentfulPaintNameHash,
      101);
  add_entry(source_id, builders::PageLoad::kEntryNameHash,
            builders::PageLoad::kNet_CacheBytes2NameHash, 512);
  // DocumentCreated entry (not serialized) and non-PageLoad entry.
  add_entry(ConvertToSourceId(2, SourceIdType::NAVIGATION_ID),
            builders::DocumentCreated::kEntryNameHash,
            builders::DocumentCreated::kNavigationSourceIdNameHash, source_id);
  add_entry(source_id, builders::Memory_Experimental::kEntryNameHash,
            builders::Memory_Experimental::kArrayBufferNameHash, 64);

  Report report;
  impl.StoreRecordingsInReport(&report);

  EXPECT_EQ(4, report.entries_size());
  histogram_tester.ExpectUniqueSample("UKM.Entries.SerializedCountFCP", 2, 1);
}

TEST(UkmRecorderImplTest, RecordNavigationDropsSourceWhenFinalUrlUnsupported) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  TestUkmObserver observer(&impl);
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});

  base::HistogramTester histogram_tester;
  SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  UkmSource::NavigationData data;
  data.urls = {GURL("https://www.a.com/"), GURL("https://www.b.com/"),
               GURL("file:///secret.html")};

  impl.RecordNavigation(source_id, data);
  observer.WaitUpdateSourceURLCallback(source_id, data.urls);

  EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
  histogram_tester.ExpectUniqueSample(
      "UKM.Sources.Dropped",
      static_cast<int>(DroppedDataReason::UNSUPPORTED_URL_SCHEME), 1);
}

TEST(UkmRecorderImplTest,
     RecordNavigationDropsSourceWhenFinalUrlIsDisallowedExtension) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      metrics::features::kRestructureMetricsConsentSettings);

  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});

  UkmSource::NavigationData data;
  data.urls = {GURL("https://www.a.com/"),
               GURL("chrome-extension://abc/page.html")};

  {
    base::HistogramTester histogram_tester;
    SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
    impl.RecordNavigation(source_id, data);

    EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
    histogram_tester.ExpectUniqueSample(
        "UKM.Sources.Dropped",
        static_cast<int>(DroppedDataReason::EXTENSION_URLS_DISABLED), 1);
  }

  impl.UpdateRecording({MSBB, EXTENSIONS});
  impl.SetIsWebstoreExtensionCallback(
      base::BindRepeating([](std::string_view) { return false; }));

  {
    base::HistogramTester histogram_tester;
    SourceId source_id = ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
    impl.RecordNavigation(source_id, data);

    EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
    histogram_tester.ExpectUniqueSample(
        "UKM.Sources.Dropped",
        static_cast<int>(DroppedDataReason::EXTENSION_NOT_SYNCED), 1);
  }
}

TEST(UkmRecorderImplTest, RecordNavigationFiltersUnsupportedIntermediateUrls) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      metrics::features::kRestructureMetricsConsentSettings);

  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});

  base::HistogramTester histogram_tester;
  SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  GURL allowed_hop("https://www.a.com/");
  GURL final_url("https://www.b.com/");
  UkmSource::NavigationData data;
  // Unsupported scheme, disallowed extension URL (MSBB-only), and empty URL
  // hops should be stripped without incrementing `UKM.Sources.Dropped`.
  data.urls = {GURL("file:///local.html"),
               GURL("chrome-extension://abc/redirect.html"), GURL(),
               allowed_hop, final_url};

  impl.RecordNavigation(source_id, data);

  ASSERT_TRUE(impl.sources_for_testing().contains(source_id));
  const UkmSource* source = impl.sources_for_testing().at(source_id).get();
  EXPECT_THAT(source->urls(), testing::ElementsAre(allowed_hop, final_url));
  EXPECT_EQ(final_url, source->url());
  histogram_tester.ExpectTotalCount("UKM.Sources.Dropped", 0);
}

TEST(UkmRecorderImplTest, RecordNavigationEmptyUrls) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  TestUkmObserver observer(&impl);
  impl.EnableRecording();
  impl.UpdateRecording({MSBB});

  base::HistogramTester histogram_tester;
  SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  UkmSource::NavigationData data;

  impl.RecordNavigation(source_id, data);
  observer.WaitUpdateSourceURLCallback(source_id, {});

  EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
  histogram_tester.ExpectTotalCount("UKM.Sources.Dropped", 0);
}

TEST(UkmRecorderImplTest, RecordNavigationDisabledRecordsDroppedOnce) {
  TestUkmRecorderImpl impl;
  impl.DisableRecording();

  base::HistogramTester histogram_tester;
  SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  UkmSource::NavigationData data;
  data.urls = {GURL("https://www.a.com/"), GURL("https://www.b.com/"),
               GURL("https://www.c.com/")};

  impl.RecordNavigation(source_id, data);

  EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
  histogram_tester.ExpectUniqueSample(
      "UKM.Sources.Dropped",
      static_cast<int>(DroppedDataReason::RECORDING_DISABLED), 1);
}

TEST(UkmRecorderImplTest, AppSchemeAllowedOnlyForValidAppIdSources) {
  TestUkmRecorderImpl impl;
  impl.EnableRecording();
  impl.UpdateRecording({MSBB, APPS});

  struct ValidAppCase {
    const char* input_url;
    const char* expected_url;
  };
  constexpr ValidAppCase kValidAppCases[] = {
      {"app://play/abcdefghijklmnopqrstuvwxyzabcdef/",
       "app://play/abcdefghijklmnopqrstuvwxyzabcdef/"},
      {"app://com.google.android.apps.docs?code=secret#frag",
       "app://com.google.android.apps.docs"},
      {"app://user:pass@com.example.app/path?token=secret#frag",
       "app://com.example.app/path"},
      {"app://borealis/12345", "app://borealis/12345"},
      {"app://CrostiniTerminal/Terminal", "app://CrostiniTerminal/Terminal"},
      {"app://snap-handle-link/Handler for snap:// URIs",
       "app://snap-handle-link/Handler%20for%20snap://%20URIs"},
      {"APP://com.example.App", "app://com.example.App"},
  };

  int64_t next_id = 1;
  {
    base::HistogramTester histogram_tester;
    for (const ValidAppCase& test_case : kValidAppCases) {
      SCOPED_TRACE(test_case.input_url);
      SourceId app_source_id =
          ConvertToSourceId(next_id++, SourceIdType::APP_ID);
      impl.UpdateSourceURL(app_source_id, GURL(test_case.input_url));
      ASSERT_TRUE(impl.sources_for_testing().contains(app_source_id));
      EXPECT_EQ(GURL(test_case.expected_url),
                impl.sources_for_testing().at(app_source_id)->url());
    }
    histogram_tester.ExpectTotalCount("UKM.Sources.Dropped", 0);
  }

  constexpr const char* kMalformedAppUrls[] = {
      "app://",      "app:///", "app:///path", "app://?code=secret",
      "app://#frag", "app:foo", "app:/foo",
  };
  {
    base::HistogramTester histogram_tester;
    for (const char* malformed_url : kMalformedAppUrls) {
      SCOPED_TRACE(malformed_url);
      SourceId app_source_id =
          ConvertToSourceId(next_id++, SourceIdType::APP_ID);
      impl.UpdateSourceURL(app_source_id, GURL(malformed_url));
      EXPECT_FALSE(impl.sources_for_testing().contains(app_source_id));
    }
    histogram_tester.ExpectUniqueSample(
        "UKM.Sources.Dropped",
        static_cast<int>(DroppedDataReason::UNSUPPORTED_URL_SCHEME),
        std::size(kMalformedAppUrls));
  }

  constexpr SourceIdType kDisallowedTypes[] = {
      SourceIdType::DEFAULT,
      SourceIdType::NAVIGATION_ID,
      SourceIdType::REDIRECT_ID,
  };
  {
    base::HistogramTester histogram_tester;
    for (SourceIdType source_type : kDisallowedTypes) {
      SourceId source_id = ConvertToSourceId(next_id++, source_type);
      impl.UpdateSourceURL(
          source_id, GURL("app://example-app/oauth-callback?code=secret#frag"));
      EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
    }
    histogram_tester.ExpectUniqueSample(
        "UKM.Sources.Dropped",
        static_cast<int>(DroppedDataReason::UNSUPPORTED_URL_SCHEME),
        std::size(kDisallowedTypes));
  }
}

TEST(UkmRecorderImplTest, RecordNavigationDropsAppSchemeRedirect) {
  base::test::TaskEnvironment task_environment;
  TestUkmRecorderImpl impl;
  TestUkmObserver observer(&impl);
  impl.EnableRecording();
  impl.UpdateRecording({MSBB, APPS});

  {
    base::HistogramTester histogram_tester;
    SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
    UkmSource::NavigationData data;
    data.urls = {GURL("https://idp.example.com/auth"),
                 GURL("app://example-app/oauth-callback?code=secret#frag")};

    impl.RecordNavigation(source_id, data);
    observer.WaitUpdateSourceURLCallback(
        source_id, {GURL("https://idp.example.com/auth"),
                    GURL("app://example-app/oauth-callback")});

    EXPECT_FALSE(impl.sources_for_testing().contains(source_id));
    histogram_tester.ExpectUniqueSample(
        "UKM.Sources.Dropped",
        static_cast<int>(DroppedDataReason::UNSUPPORTED_URL_SCHEME), 1);
  }

  {
    base::HistogramTester histogram_tester;
    SourceId source_id = ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
    GURL final_url("https://www.example.com/");
    UkmSource::NavigationData data;
    data.urls = {GURL("app://example-app/oauth-callback?code=secret#frag"),
                 final_url};

    impl.RecordNavigation(source_id, data);
    observer.WaitUpdateSourceURLCallback(
        source_id, {GURL("app://example-app/oauth-callback"), final_url});

    ASSERT_TRUE(impl.sources_for_testing().contains(source_id));
    EXPECT_THAT(impl.sources_for_testing().at(source_id)->urls(),
                testing::ElementsAre(final_url));
    histogram_tester.ExpectTotalCount("UKM.Sources.Dropped", 0);
  }
}

namespace {

constexpr char kEventA[] = "My.EventA";
constexpr char kEventB[] = "My.EventB";

// A TestUkmRecorderImpl with stub events that pass the HasUnknownMetrics
// check, and with recording enabled and every entry sampled in.
class TestUkmRecorderImplWithStubEvents : public TestUkmRecorderImpl {
 public:
  using UkmRecorderImpl::StoreRecordingsInReport;
  using UkmRecorderImpl::UpdateSourceURL;

  TestUkmRecorderImplWithStubEvents() {
    EnableRecording();
    UpdateRecording({MSBB});
    SetSamplingForTesting(1);
  }

  const builders::DecodeMap& GetDecodeMap() const override {
    return decode_map_;
  }

  void AddTestEntry(SourceId source_id, std::string_view event_name) {
    auto entry = mojom::UkmEntry::New();
    entry->source_id = source_id;
    entry->event_hash = base::HashMetricName(event_name);
    AddEntry(std::move(entry));
  }

  size_t CountEntries(SourceId source_id, std::string_view event_name) const {
    const uint64_t event_hash = base::HashMetricName(event_name);
    return std::ranges::count_if(entries_for_testing(), [&](const auto& entry) {
      return entry->source_id == source_id && entry->event_hash == event_hash;
    });
  }

 private:
  builders::DecodeMap decode_map_ = {
      {base::HashMetricName(kEventA), {kEventA, {}}},
      {base::HashMetricName(kEventB), {kEventB, {}}},
  };
};

}  // namespace

// Tests the default per-source entry limit of 1000, shared by all events of the
// source.
TEST(UkmRecorderImplTest, PerSourceEntryLimitDefault) {
  TestUkmRecorderImplWithStubEvents impl;
  const SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);

  for (int i = 0; i < 600; ++i) {
    impl.AddTestEntry(source_id, kEventA);
  }
  for (int i = 0; i < 600; ++i) {
    impl.AddTestEntry(source_id, kEventB);
  }

  EXPECT_EQ(600u, impl.CountEntries(source_id, kEventA));
  EXPECT_EQ(400u, impl.CountEntries(source_id, kEventB));
}

// Tests that entries are dropped once a source reaches its limit, and that the
// drop is reported in the event aggregate.
TEST(UkmRecorderImplTest, PerSourceEntryLimit) {
  base::HistogramTester histogram_tester;
  TestUkmRecorderImplWithStubEvents impl;
  impl.SetMaxEntriesPerSourceForTesting(3);
  const SourceId source_a = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  const SourceId source_b = ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);

  impl.AddTestEntry(source_a, kEventA);
  impl.AddTestEntry(source_a, kEventA);
  impl.AddTestEntry(source_a, kEventB);
  impl.AddTestEntry(source_a, kEventB);
  impl.AddTestEntry(source_b, kEventB);

  EXPECT_EQ(2u, impl.CountEntries(source_a, kEventA));
  EXPECT_EQ(1u, impl.CountEntries(source_a, kEventB));
  EXPECT_EQ(1u, impl.CountEntries(source_b, kEventB));
  histogram_tester.ExpectUniqueSample("UKM.Entries.Dropped",
                                      DroppedDataReason::MAX_PER_SOURCE_HIT, 1);
  histogram_tester.ExpectUniqueSample(
      "UKM.Entries.Dropped.MaxPerSourceHit.ByEntryHash",
      base::HashMetricName(kEventB) & 0x7fffffff, 1);

  Report report;
  impl.StoreRecordingsInReport(&report);
  bool found_aggregate = false;
  for (const auto& aggregate : report.aggregates()) {
    if (aggregate.event_hash() == base::HashMetricName(kEventB)) {
      found_aggregate = true;
      EXPECT_EQ(3u, aggregate.total_count());
      EXPECT_EQ(1u, aggregate.dropped_due_to_limits());
    }
  }
  EXPECT_TRUE(found_aggregate);
}

// Tests that the per-source entry counts are reset after a report is stored.
TEST(UkmRecorderImplTest, PerSourceEntryLimitResetAfterReport) {
  TestUkmRecorderImplWithStubEvents impl;
  impl.SetMaxEntriesPerSourceForTesting(2);
  const SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);

  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(source_id, kEventA);
  }
  EXPECT_EQ(2u, impl.CountEntries(source_id, kEventA));

  Report report;
  impl.StoreRecordingsInReport(&report);
  EXPECT_EQ(0u, impl.entries_for_testing().size());

  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(source_id, kEventA);
  }
  EXPECT_EQ(2u, impl.CountEntries(source_id, kEventA));
}

// Tests that the per-source entry counts are reset when the source's entries
// are purged, and kept for sources that are not purged.
TEST(UkmRecorderImplTest, PerSourceEntryLimitResetOnPurge) {
  TestUkmRecorderImplWithStubEvents impl;
  impl.SetMaxEntriesPerSourceForTesting(2);
  const SourceId purged_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);
  const SourceId kept_id = ConvertToSourceId(2, SourceIdType::NAVIGATION_ID);
  impl.UpdateSourceURL(purged_id, GURL("http://purged.com"));
  impl.UpdateSourceURL(kept_id, GURL("https://kept.com"));
  ASSERT_TRUE(impl.sources_for_testing().contains(purged_id));
  ASSERT_TRUE(impl.sources_for_testing().contains(kept_id));

  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(purged_id, kEventA);
    impl.AddTestEntry(kept_id, kEventA);
  }
  EXPECT_EQ(2u, impl.CountEntries(purged_id, kEventA));
  EXPECT_EQ(2u, impl.CountEntries(kept_id, kEventA));

  impl.PurgeRecordingsWithUrlScheme(url::kHttpScheme);
  EXPECT_EQ(0u, impl.CountEntries(purged_id, kEventA));
  EXPECT_EQ(2u, impl.CountEntries(kept_id, kEventA));

  // The purged source gets a new budget. The other source is still at its
  // limit.
  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(purged_id, kEventA);
  }
  impl.AddTestEntry(kept_id, kEventA);
  impl.AddTestEntry(kept_id, kEventB);
  EXPECT_EQ(2u, impl.CountEntries(purged_id, kEventA));
  EXPECT_EQ(2u, impl.CountEntries(kept_id, kEventA));
  EXPECT_EQ(0u, impl.CountEntries(kept_id, kEventB));

  // Purging everything resets all counts.
  impl.Purge();
  EXPECT_EQ(0u, impl.entries_for_testing().size());
  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(kept_id, kEventA);
  }
  EXPECT_EQ(2u, impl.CountEntries(kept_id, kEventA));
}

// Tests that entries dropped by sampling do not count towards the per-source
// entry limit.
TEST(UkmRecorderImplTest, PerSourceEntryLimitIgnoresSampledOutEntries) {
  TestUkmRecorderImplWithStubEvents impl;
  impl.SetMaxEntriesPerSourceForTesting(2);
  const SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);

  impl.SetSamplingForTesting(0);  // Sample everything out.
  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(source_id, kEventA);
  }
  EXPECT_EQ(0u, impl.entries_for_testing().size());

  impl.SetSamplingForTesting(1);  // Sample everything in.
  for (int i = 0; i < 3; ++i) {
    impl.AddTestEntry(source_id, kEventA);
  }
  EXPECT_EQ(2u, impl.CountEntries(source_id, kEventA));
}

// Tests that this process's NoURLSourceId() is limited like any other source.
TEST(UkmRecorderImplTest, PerSourceEntryLimitAppliesToNoUrlSource) {
  base::HistogramTester histogram_tester;
  TestUkmRecorderImplWithStubEvents impl;
  impl.SetMaxEntriesPerSourceForTesting(2);
  const SourceId no_url_id = NoURLSourceId();

  for (int i = 0; i < 5; ++i) {
    impl.AddTestEntry(no_url_id, kEventA);
  }

  EXPECT_EQ(2u, impl.CountEntries(no_url_id, kEventA));
  histogram_tester.ExpectUniqueSample("UKM.Entries.Dropped",
                                      DroppedDataReason::MAX_PER_SOURCE_HIT, 3);
}

// Tests that observers are still notified of entries dropped due to the
// per-source entry limit.
TEST(UkmRecorderImplTest, ObserverNotifiedWhenPerSourceEntryLimitHit) {
  base::test::TaskEnvironment env;
  TestAutoSetUkmRecorderWithMockEntries test_ukm_recorder;
  test_ukm_recorder.SetMaxEntriesPerSourceForTesting(1);
  TestUkmObserver test_observer(&test_ukm_recorder);
  const SourceId source_id = ConvertToSourceId(1, SourceIdType::NAVIGATION_ID);

  for (int i = 0; i < 2; ++i) {
    auto entry = mojom::UkmEntry::New();
    entry->event_hash = kTestEntryHash;
    entry->source_id = source_id;
    entry->metrics[kTestMetricsHash] = i;
    test_ukm_recorder.AddEntry(entry->Clone());
    test_observer.WaitAddEntryCallback(kTestEntryHash, std::move(entry));
  }

  // Only the first entry is kept, but the observer saw both.
  EXPECT_EQ(1u, test_ukm_recorder.entries_for_testing().size());
}

}  // namespace ukm
