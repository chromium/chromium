// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/metrics_service.h"

#include <stdint.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_snapshot_manager.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/persistent_histogram_allocator.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/metrics/statistics_recorder.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/to_string.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/thread_annotations.h"
#include "base/threading/platform_thread.h"
#include "build/build_config.h"
#include "components/metrics/birth_year_offset_state.h"
#include "components/metrics/clean_exit_beacon.h"
#include "components/metrics/client_info.h"
#include "components/metrics/cloned_install_detector.h"
#include "components/metrics/environment_recorder.h"
#include "components/metrics/log_decoder.h"
#include "components/metrics/metrics_features.h"
#include "components/metrics/metrics_log.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/metrics/metrics_scheduler.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/metrics_upload_scheduler.h"
#include "components/metrics/persistent_system_profile.h"
#include "components/metrics/stability_metrics_helper.h"
#include "components/metrics/stability_metrics_provider.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/metrics/test/test_metrics_provider.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/metrics/unsent_log_store_metrics_impl.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/active_field_trials.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/chrome_user_metrics_extension.pb.h"
#include "third_party/metrics_proto/system_profile.pb.h"
#include "third_party/zlib/google/compression_utils.h"

namespace metrics {
namespace {

const char kTestPrefName[] = "TestPref";

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
const char kBeforeBackgroundHistogram[] = "Test.BeforeBackground";
const char kBeforeForegroundHistogram[] = "Test.BeforeForeground";
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

class TestUnsentLogStore : public UnsentLogStore {
 public:
  explicit TestUnsentLogStore(PrefService* service)
      : UnsentLogStore(std::make_unique<UnsentLogStoreMetricsImpl>(
                           UnsentLogStoreMetricsImpl::LogQueue::kUser),
                       service,
                       kTestPrefName,
                       nullptr,
                       // Set to 3 so logs are not dropped in the test.
                       UnsentLogStore::UnsentLogStoreLimits{
                           .min_log_count = 3,
                       },
                       /*signing_key=*/std::string(),
                       /*logs_event_manager=*/nullptr) {}
  ~TestUnsentLogStore() override = default;

  TestUnsentLogStore(const TestUnsentLogStore&) = delete;
  TestUnsentLogStore& operator=(const TestUnsentLogStore&) = delete;

  static void RegisterPrefs(PrefRegistrySimple* registry) {
    registry->RegisterListPref(kTestPrefName);
  }
};

// Returns true if |id| is present in |proto|'s collection of FieldTrials.
bool IsFieldTrialPresent(const SystemProfileProto& proto,
                         const std::string& trial_name,
                         const std::string& group_name) {
  const variations::ActiveGroupId id =
      variations::MakeActiveGroupId(trial_name, group_name);

  for (const auto& trial : proto.field_trial()) {
    if (trial.name_id() == id.name && trial.group_id() == id.group) {
      return true;
    }
  }
  return false;
}

class TestMetricsService : public MetricsService {
 public:
  TestMetricsService(MetricsStateManager* state_manager,
                     MetricsServiceClient* client,
                     PrefService* local_state)
      : MetricsService(state_manager, client, local_state) {}

  TestMetricsService(const TestMetricsService&) = delete;
  TestMetricsService& operator=(const TestMetricsService&) = delete;

  ~TestMetricsService() override = default;

  using MetricsService::INIT_TASK_DONE;
  using MetricsService::INIT_TASK_SCHEDULED;
  using MetricsService::RecordCurrentEnvironment;
  using MetricsService::RecordCurrentEnvironmentHelper;
  using MetricsService::SENDING_LOGS;
  using MetricsService::state;

  // MetricsService:
  void SetPersistentSystemProfile(const std::string& serialized_proto,
                                  bool complete) override {
    persistent_system_profile_provided_ = true;
    persistent_system_profile_complete_ = complete;
    persistent_system_profile_ = serialized_proto;
  }

  bool persistent_system_profile_provided() const {
    return persistent_system_profile_provided_;
  }
  bool persistent_system_profile_complete() const {
    return persistent_system_profile_complete_;
  }
  const std::string& persistent_system_profile() const {
    return persistent_system_profile_;
  }

 private:
  bool persistent_system_profile_provided_ = false;
  bool persistent_system_profile_complete_ = false;
  std::string persistent_system_profile_;
};

class TestMetricsLog : public MetricsLog {
 public:
  TestMetricsLog(const std::string& client_id,
                 int session_id,
                 MetricsServiceClient* client)
      : MetricsLog(client_id, session_id, MetricsLog::ONGOING_LOG, client) {}

  TestMetricsLog(const TestMetricsLog&) = delete;
  TestMetricsLog& operator=(const TestMetricsLog&) = delete;

  ~TestMetricsLog() override = default;
};

const char kOnDidCreateMetricsLogHistogramName[] = "Test.OnDidCreateMetricsLog";

class TestMetricsProviderForOnDidCreateMetricsLog : public TestMetricsProvider {
 public:
  TestMetricsProviderForOnDidCreateMetricsLog() = default;
  ~TestMetricsProviderForOnDidCreateMetricsLog() override = default;

  void OnDidCreateMetricsLog() override {
    base::UmaHistogramBoolean(kOnDidCreateMetricsLogHistogramName, true);
  }
};

const char kProvideHistogramsHistogramName[] = "Test.ProvideHistograms";

class TestMetricsProviderForProvideHistograms : public TestMetricsProvider {
 public:
  TestMetricsProviderForProvideHistograms() = default;
  ~TestMetricsProviderForProvideHistograms() override = default;

  bool ProvideHistograms() override {
    base::UmaHistogramBoolean(kProvideHistogramsHistogramName, true);
    return true;
  }

  void ProvideCurrentSessionData(
      ChromeUserMetricsExtension* uma_proto) override {
    MetricsProvider::ProvideCurrentSessionData(uma_proto);
  }
};

class TestMetricsProviderForProvideHistogramsEarlyReturn
    : public TestMetricsProviderForProvideHistograms {
 public:
  TestMetricsProviderForProvideHistogramsEarlyReturn() = default;
  ~TestMetricsProviderForProvideHistogramsEarlyReturn() override = default;

  void OnDidCreateMetricsLog() override {}
};

class TestIndependentMetricsProvider : public MetricsProvider {
 public:
  TestIndependentMetricsProvider() = default;
  ~TestIndependentMetricsProvider() override = default;

  // MetricsProvider:
  bool HasIndependentMetrics() override {
    // Only return true the first time this is called (i.e., we only have one
    // independent log to provide).
    if (!has_independent_metrics_called_) {
      has_independent_metrics_called_ = true;
      return true;
    }
    return false;
  }
  void ProvideIndependentMetrics(
      base::OnceClosure serialize_log_callback,
      base::OnceCallback<void(bool)> done_callback,
      ChromeUserMetricsExtension* uma_proto,
      base::HistogramSnapshotManager* snapshot_manager) override {
    provide_independent_metrics_called_ = true;
    uma_proto->set_client_id(123);
    std::move(done_callback).Run(true);
  }

  bool has_independent_metrics_called() const {
    return has_independent_metrics_called_;
  }

  bool provide_independent_metrics_called() const {
    return provide_independent_metrics_called_;
  }

 private:
  bool has_independent_metrics_called_ = false;
  bool provide_independent_metrics_called_ = false;
};

class DeferredIndependentMetricsProvider : public MetricsProvider {
 public:
  DeferredIndependentMetricsProvider() = default;
  ~DeferredIndependentMetricsProvider() override = default;

  // MetricsProvider:
  bool HasIndependentMetrics() override {
    ++has_independent_metrics_calls_;
    return has_metrics_;
  }

  void ProvideIndependentMetrics(
      base::OnceClosure serialize_log_callback,
      base::OnceCallback<void(bool)> done_callback,
      ChromeUserMetricsExtension* uma_proto,
      base::HistogramSnapshotManager* snapshot_manager) override {
    ++provide_independent_metrics_calls_;
    uma_proto->set_client_id(123);
    pending_done_callback_ = std::move(done_callback);
  }

  int has_independent_metrics_calls() const {
    return has_independent_metrics_calls_;
  }
  int provide_independent_metrics_calls() const {
    return provide_independent_metrics_calls_;
  }
  bool HasPendingDoneCallback() const {
    return !pending_done_callback_.is_null();
  }
  void RunPendingDoneCallback(bool success) {
    std::move(pending_done_callback_).Run(success);
  }
  void set_has_metrics(bool has_metrics) { has_metrics_ = has_metrics; }

 private:
  bool has_metrics_ = true;
  int has_independent_metrics_calls_ = 0;
  int provide_independent_metrics_calls_ = 0;
  base::OnceCallback<void(bool)> pending_done_callback_;
};

class CapturingMetricsServiceClient : public TestMetricsServiceClient {
 public:
  void CollectFinalMetricsForLog(base::OnceClosure done_callback) override {
    pending_callback_ = std::move(done_callback);
  }

  bool HasPendingCallback() const { return !pending_callback_.is_null(); }
  void RunPendingCallback() { std::move(pending_callback_).Run(); }

 private:
  base::OnceClosure pending_callback_;
};

class CountingDidCreateMetricsProvider : public TestMetricsProvider {
 public:
  void OnDidCreateMetricsLog() override { ++did_create_calls_; }
  int did_create_calls() const { return did_create_calls_; }

 private:
  int did_create_calls_ = 0;
};

class MetricsServiceTest : public testing::Test {
 public:
  MetricsServiceTest()
      : enabled_state_provider_(new TestEnabledStateProvider(false, false)) {
    base::SetRecordActionTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
    MetricsService::RegisterPrefs(testing_local_state_.registry());
  }

  MetricsServiceTest(const MetricsServiceTest&) = delete;
  MetricsServiceTest& operator=(const MetricsServiceTest&) = delete;

  ~MetricsServiceTest() override = default;

  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  MetricsStateManager* GetMetricsStateManager(
      const base::FilePath& user_data_dir = base::FilePath(),
      StartupVisibility startup_visibility = StartupVisibility::kUnknown) {
    // Lazy-initialize the metrics_state_manager so that it correctly reads the
    // stability state from prefs after tests have a chance to initialize it.
    if (!metrics_state_manager_) {
      metrics_state_manager_ = MetricsStateManager::Create(
          GetLocalState(), enabled_state_provider_.get(), std::wstring(),
          user_data_dir, startup_visibility, EntropyParams{},
          MetricsStateManager::StoreClientInfoCallback(),
          MetricsStateManager::LoadClientInfoCallback(),
          /*enable_birth_year_offset=*/true);
      metrics_state_manager_->InstantiateFieldTrialList();
    }
    return metrics_state_manager_.get();
  }

  std::unique_ptr<TestUnsentLogStore> InitializeTestLogStoreAndGet() {
    TestUnsentLogStore::RegisterPrefs(testing_local_state_.registry());
    return std::make_unique<TestUnsentLogStore>(GetLocalState());
  }

  PrefService* GetLocalState() { return &testing_local_state_; }

  // Sets metrics reporting as enabled for testing.
  void EnableMetricsReporting() { SetMetricsReporting(true); }

  // Sets metrics reporting for testing.
  void SetMetricsReporting(bool enabled) {
    enabled_state_provider_->set_consent(enabled);
    enabled_state_provider_->set_enabled(enabled);
  }

  // Finds a histogram with the specified |name_hash| in |histograms|.
  const base::HistogramBase* FindHistogram(
      const base::StatisticsRecorder::Histograms& histograms,
      uint64_t name_hash) {
    for (const base::HistogramBase* histogram : histograms) {
      if (name_hash == base::HashMetricName(histogram->histogram_name())) {
        return histogram;
      }
    }
    return nullptr;
  }

  // Checks whether |uma_log| contains any histograms that are not flagged
  // with kUmaStabilityHistogramFlag. Stability logs should only contain such
  // histograms.
  void CheckForNonStabilityHistograms(
      const ChromeUserMetricsExtension& uma_log) {
    const int kStabilityFlags = base::HistogramBase::kUmaStabilityHistogramFlag;
    const base::StatisticsRecorder::Histograms histograms =
        base::StatisticsRecorder::GetHistograms();
    for (int i = 0; i < uma_log.histogram_event_size(); ++i) {
      const uint64_t hash = uma_log.histogram_event(i).name_hash();

      const base::HistogramBase* histogram = FindHistogram(histograms, hash);
      EXPECT_TRUE(histogram) << hash;

      EXPECT_TRUE(histogram->HasFlags(kStabilityFlags)) << hash;
    }
  }

  // Returns the number of samples logged to the specified histogram or 0 if
  // the histogram was not found.
  int GetHistogramSampleCount(const ChromeUserMetricsExtension& uma_log,
                              std::string_view histogram_name) {
    const auto histogram_name_hash = base::HashMetricName(histogram_name);
    int samples = 0;
    for (int i = 0; i < uma_log.histogram_event_size(); ++i) {
      const auto& histogram = uma_log.histogram_event(i);
      if (histogram.name_hash() == histogram_name_hash) {
        for (int j = 0; j < histogram.bucket_size(); ++j) {
          const auto& bucket = histogram.bucket(j);
          // Per proto comments, count field not being set means 1 sample.
          samples += (!bucket.has_count() ? 1 : bucket.count());
        }
      }
    }
    return samples;
  }

  // Returns the sampled count of the |kOnDidCreateMetricsLogHistogramName|
  // histogram in the currently staged log in |test_log_store|.
  int GetSampleCountOfOnDidCreateLogHistogram(MetricsLogStore* test_log_store) {
    ChromeUserMetricsExtension log;
    EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
    return GetHistogramSampleCount(log, kOnDidCreateMetricsLogHistogramName);
  }

  int GetNumberOfUserActions(MetricsLogStore* test_log_store) {
    ChromeUserMetricsExtension log;
    EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
    return log.user_action_event_size();
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // Returns the value of `fg_bg_id` in the the currently staged log in
  // `test_log_store`.
  int GetFgBgId(MetricsLogStore* test_log_store) {
    ChromeUserMetricsExtension log;
    EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
    EXPECT_TRUE(log.system_profile().has_fg_bg_id());
    return log.system_profile().fg_bg_id();
  }

  // Returns the sample count of the `kBeforeBackgroundHistogram` histogram in
  // the currently staged log in `test_log_store`.
  int GetSampleCountOfBeforeBackgroundHistogram(
      MetricsLogStore* test_log_store) {
    ChromeUserMetricsExtension log;
    EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
    return GetHistogramSampleCount(log, kBeforeBackgroundHistogram);
  }

  // Returns the sample count of the `kBeforeForegroundHistogram` histogram in
  // the currently staged log in `test_log_store`.
  int GetSampleCountOfBeforeForegroundHistogram(
      MetricsLogStore* test_log_store) {
    ChromeUserMetricsExtension log;
    EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
    return GetHistogramSampleCount(log, kBeforeForegroundHistogram);
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

  const base::FilePath user_data_dir_path() { return temp_dir_.GetPath(); }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

 private:
  std::unique_ptr<TestEnabledStateProvider> enabled_state_provider_;
  TestingPrefServiceSimple testing_local_state_;
  std::unique_ptr<MetricsStateManager> metrics_state_manager_;
  base::ScopedTempDir temp_dir_;
};

struct StartupVisibilityTestParams {
  metrics::StartupVisibility startup_visibility;
  bool expected_beacon_value;
};

class MetricsServiceTestWithStartupVisibility
    : public MetricsServiceTest,
      public ::testing::WithParamInterface<StartupVisibilityTestParams> {};

class ExperimentTestMetricsProvider : public TestMetricsProvider {
 public:
  explicit ExperimentTestMetricsProvider(
      base::FieldTrial* profile_metrics_trial,
      base::FieldTrial* session_data_trial)
      : profile_metrics_trial_(profile_metrics_trial),
        session_data_trial_(session_data_trial) {}

  ~ExperimentTestMetricsProvider() override = default;

  void ProvideSystemProfileMetrics(
      SystemProfileProto* system_profile_proto) override {
    TestMetricsProvider::ProvideSystemProfileMetrics(system_profile_proto);
    profile_metrics_trial_->Activate();
  }

  void ProvideCurrentSessionData(
      ChromeUserMetricsExtension* uma_proto) override {
    TestMetricsProvider::ProvideCurrentSessionData(uma_proto);
    session_data_trial_->Activate();
  }

 private:
  raw_ptr<base::FieldTrial> profile_metrics_trial_;
  raw_ptr<base::FieldTrial> session_data_trial_;
};

bool HistogramExists(std::string_view name) {
  return base::StatisticsRecorder::FindHistogram(name) != nullptr;
}

base::HistogramBase::Count32 GetHistogramDeltaTotalCount(
    std::string_view name) {
  return base::StatisticsRecorder::FindHistogram(name)
      ->SnapshotDelta()
      ->TotalCount();
}

}  // namespace

TEST_F(MetricsServiceTest, Purge) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();

  // Populate the log store with various types of logs.
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  test_log_store->StoreLog("dummy ongoing log", MetricsLog::ONGOING_LOG,
                           LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  test_log_store->StageNextLog();
  test_log_store->StoreLog("more ongoing log", MetricsLog::ONGOING_LOG,
                           LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  test_log_store->StoreLog("stability log", MetricsLog::INITIAL_STABILITY_LOG,
                           LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  test_log_store->SetAlternateOngoingLogStore(InitializeTestLogStoreAndGet());
  test_log_store->StoreLog("alternate log", MetricsLog::ONGOING_LOG,
                           LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);

  // Populate a saved system profile in prefs as well.
  GetLocalState()->SetString(prefs::kStabilitySavedSystemProfile, "profile");
  GetLocalState()->SetString(prefs::kStabilitySavedSystemProfileHash, "hash");

  EXPECT_TRUE(test_log_store->has_staged_log());
  EXPECT_TRUE(test_log_store->has_unsent_logs());

  // Purge data.
  service.Purge();

  // Verify log store and saved system profile are empty.
  EXPECT_FALSE(test_log_store->has_staged_log());
  EXPECT_FALSE(test_log_store->has_unsent_logs());
  EXPECT_TRUE(
      GetLocalState()->GetString(prefs::kStabilitySavedSystemProfile).empty());
  EXPECT_TRUE(GetLocalState()
                  ->GetString(prefs::kStabilitySavedSystemProfileHash)
                  .empty());
}

TEST_F(MetricsServiceTest, RecordId) {
  EnableMetricsReporting();
  GetMetricsStateManager(user_data_dir_path())->ForceClientIdCreation();

  // Set an initial value for the record-ids, to make them predictable.
  GetLocalState()->SetInteger(prefs::kMetricsLogRecordId, 1000);

  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(user_data_dir_path()),
                             &client, GetLocalState());

  auto log1 = service.CreateLogForTesting(MetricsLog::ONGOING_LOG);
  auto log2 = service.CreateLogForTesting(MetricsLog::INITIAL_STABILITY_LOG);
  auto log3 = service.CreateLogForTesting(MetricsLog::INDEPENDENT_LOG);

  EXPECT_EQ(1001, log1->uma_proto()->record_id());
  EXPECT_EQ(1002, log2->uma_proto()->record_id());
  EXPECT_EQ(1003, log3->uma_proto()->record_id());
}

TEST_F(MetricsServiceTest, InitialStabilityLogAfterCleanShutDown) {
  base::HistogramTester histogram_tester;
  EnableMetricsReporting();
  // Write a beacon file indicating that Chrome exited cleanly. Note that the
  // crash streak value is arbitrary.
  const base::FilePath beacon_file_path =
      user_data_dir_path().Append(kCleanExitBeaconFilename);
  ASSERT_TRUE(base::WriteFile(
      beacon_file_path, CleanExitBeacon::CreateBeaconFileContentsForTesting(
                            /*exited_cleanly=*/true, /*crash_streak=*/1)));

  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(user_data_dir_path()),
                             &client, GetLocalState());

  TestMetricsProvider* test_provider = new TestMetricsProvider();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();

  // No initial stability log should be generated.
  EXPECT_FALSE(service.has_unsent_logs());

  // Ensure that HasPreviousSessionData() is always called on providers,
  // for consistency, even if other conditions already indicate their presence.
  EXPECT_TRUE(test_provider->has_initial_stability_metrics_called());

  // The test provider should not have been called upon to provide initial
  // stability nor regular stability metrics.
  EXPECT_FALSE(test_provider->provide_initial_stability_metrics_called());
  EXPECT_FALSE(test_provider->provide_stability_metrics_called());

  // As there wasn't an unclean shutdown, no browser crash samples should have
  // been emitted.
  histogram_tester.ExpectBucketCount("Stability.Counts2",
                                     StabilityEventType::kBrowserCrash, 0);
}

TEST_F(MetricsServiceTest, InitialStabilityLogAtProviderRequest) {
  base::HistogramTester histogram_tester;
  EnableMetricsReporting();

  // Save an existing system profile to prefs, to correspond to what would be
  // saved from a previous session.
  TestMetricsServiceClient client;
  TestMetricsLog log("0a94430b-18e5-43c8-a657-580f7e855ce1", 1, &client);
  // Manually override the log's session hash to something else to verify that
  // stability logs created later on using this environment will contain that
  // session hash.
  uint64_t modified_session_hash =
      log.uma_proto()->system_profile().session_hash() + 1;
  log.uma_proto()->mutable_system_profile()->set_session_hash(
      modified_session_hash);
  DelegatingProvider delegating_provider;
  TestMetricsService::RecordCurrentEnvironmentHelper(&log, GetLocalState(),
                                                     &delegating_provider);

  // Record stability build time and version from previous session, so that
  // stability metrics (including exited cleanly flag) won't be cleared.
  EnvironmentRecorder(GetLocalState())
      .SetBuildtimeAndVersion(MetricsLog::GetBuildTime(),
                              client.GetVersionString());

  // Write a beacon file indicating that Chrome exited cleanly. Note that the
  // crash streak value is arbitrary.
  const base::FilePath beacon_file_path =
      user_data_dir_path().Append(kCleanExitBeaconFilename);
  ASSERT_TRUE(base::WriteFile(
      beacon_file_path, CleanExitBeacon::CreateBeaconFileContentsForTesting(
                            /*exited_cleanly=*/true, /*crash_streak=*/1)));

  TestMetricsService service(GetMetricsStateManager(user_data_dir_path()),
                             &client, GetLocalState());
  // Add a metrics provider that requests a stability log.
  TestMetricsProvider* test_provider = new TestMetricsProvider();
  test_provider->set_has_initial_stability_metrics(true);
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();

  // The initial stability log should be generated and persisted in unsent logs.
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  EXPECT_TRUE(test_log_store->has_unsent_logs());
  EXPECT_FALSE(test_log_store->has_staged_log());

  // Ensure that HasPreviousSessionData() is always called on providers,
  // for consistency, even if other conditions already indicate their presence.
  EXPECT_TRUE(test_provider->has_initial_stability_metrics_called());

  // The test provider should have been called upon to provide initial
  // stability and regular stability metrics.
  EXPECT_TRUE(test_provider->provide_initial_stability_metrics_called());
  EXPECT_TRUE(test_provider->provide_stability_metrics_called());

  // Stage the log and retrieve it.
  test_log_store->StageNextLog();
  EXPECT_TRUE(test_log_store->has_staged_log());

  ChromeUserMetricsExtension uma_log;
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &uma_log));

  EXPECT_TRUE(uma_log.has_client_id());
  EXPECT_TRUE(uma_log.has_session_id());
  EXPECT_TRUE(uma_log.has_system_profile());
  EXPECT_TRUE(uma_log.system_profile().has_session_hash());
  EXPECT_EQ(modified_session_hash, uma_log.system_profile().session_hash());
  EXPECT_EQ(0, uma_log.user_action_event_size());
  EXPECT_EQ(0, uma_log.omnibox_event_size());
  CheckForNonStabilityHistograms(uma_log);
  EXPECT_EQ(
      1, GetHistogramSampleCount(uma_log, "UMA.InitialStabilityRecordBeacon"));

  // As there wasn't an unclean shutdown, no browser crash samples should have
  // been emitted.
  histogram_tester.ExpectBucketCount("Stability.Counts2",
                                     StabilityEventType::kBrowserCrash, 0);
}

TEST_F(MetricsServiceTest, IndependentLogAtProviderRequest) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Create a a provider that will have one independent log to provide.
  auto* test_provider = new TestIndependentMetricsProvider();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Verify that the independent log provider has not yet been called, and emit
  // a histogram. This histogram should not be put into the independent log.
  EXPECT_FALSE(test_provider->has_independent_metrics_called());
  EXPECT_FALSE(test_provider->provide_independent_metrics_called());
  const std::string test_histogram = "Test.Histogram";
  base::UmaHistogramBoolean(test_histogram, true);

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time by another |initialization_delay|, which is when
  // metrics providers are called to provide independent logs.
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_TRUE(test_provider->has_independent_metrics_called());
  EXPECT_TRUE(test_provider->provide_independent_metrics_called());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| twice, we only need to fast forward by
  // N - 2 * |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      2 * initialization_delay);
  EXPECT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  MetricsLogStore* test_log_store = service.LogStoreForTest();

  // The currently staged log should be the independent log created by the
  // independent log provider. The log should have a client id of 123. It should
  // also not contain |test_histogram|.
  ASSERT_TRUE(test_log_store->has_staged_log());
  ChromeUserMetricsExtension uma_log;
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &uma_log));
  EXPECT_EQ(uma_log.client_id(), 123UL);
  EXPECT_EQ(GetHistogramSampleCount(uma_log, test_histogram), 0);

  // Discard the staged log and stage the next one. It should be the first
  // ongoing log.
  test_log_store->DiscardStagedLog();
  ASSERT_TRUE(test_log_store->has_unsent_logs());
  test_log_store->StageNextLog();
  ASSERT_TRUE(test_log_store->has_staged_log());

  // Verify that the first ongoing log contains |test_histogram| (it should not
  // have been put into the independent log).
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &uma_log));
  EXPECT_EQ(GetHistogramSampleCount(uma_log, test_histogram), 1);

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting(test_histogram);
}

TEST_F(MetricsServiceTest, OnDidCreateMetricsLogAtShutdown) {
  base::HistogramTester histogram_tester;
  EnableMetricsReporting();
  TestMetricsServiceClient client;

  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Create a provider that will log to |kOnDidCreateMetricsLogHistogramName|
  // in OnDidCreateMetricsLog().
  auto* test_provider = new TestMetricsProviderForOnDidCreateMetricsLog();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();

  // OnDidCreateMetricsLog() is called once when the first ongoing log is
  // created.
  histogram_tester.ExpectBucketCount(kOnDidCreateMetricsLogHistogramName, true,
                                     1);
  service.Stop();

  // OnDidCreateMetricsLog() will be called during shutdown to emit histograms.
  histogram_tester.ExpectBucketCount(kOnDidCreateMetricsLogHistogramName, true,
                                     2);

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kOnDidCreateMetricsLogHistogramName);
}

TEST_F(MetricsServiceTest, ProvideHistograms) {
  base::HistogramTester histogram_tester;
  EnableMetricsReporting();
  TestMetricsServiceClient client;

  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Create a provider that will log to |kProvideHistogramsHistogramName|
  // in ProvideHistograms().
  auto* test_provider = new TestMetricsProviderForProvideHistograms();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();

  // ProvideHistograms() is called in OnDidCreateMetricsLog().
  histogram_tester.ExpectBucketCount(kProvideHistogramsHistogramName, true, 1);

  service.StageCurrentLogForTest();

  histogram_tester.ExpectBucketCount(kProvideHistogramsHistogramName, true, 2);

  service.Stop();

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kProvideHistogramsHistogramName);
}

TEST_F(MetricsServiceTest, ProvideHistogramsEarlyReturn) {
  base::HistogramTester histogram_tester;
  EnableMetricsReporting();
  TestMetricsServiceClient client;

  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Create a provider that will log to |kOnDidCreateMetricsLogHistogramName|
  // in OnDidCreateMetricsLog().
  auto* test_provider =
      new TestMetricsProviderForProvideHistogramsEarlyReturn();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();

  // Make sure no histogram is emitted when having an early return.
  histogram_tester.ExpectBucketCount(kProvideHistogramsHistogramName, true, 0);

  service.StageCurrentLogForTest();
  // ProvideHistograms() should be called in ProvideCurrentSessionData() if
  // histograms haven't been emitted.
  histogram_tester.ExpectBucketCount(kProvideHistogramsHistogramName, true, 1);

  // Try another log to make sure emission status is reset between logs.
  service.LogStoreForTest()->DiscardStagedLog();
  service.StageCurrentLogForTest();
  histogram_tester.ExpectBucketCount(kProvideHistogramsHistogramName, true, 2);

  service.Stop();

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kProvideHistogramsHistogramName);
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Verifies that logs contain a proper `fg_bg_id`, which changes upon
// backgrounding or foregrounding.
TEST_F(MetricsServiceTest, FgBgId) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Immediately send a foreground notification to simulate the application
  // being launched. This should not close the current log (since it is too
  // early to do so), and it should not cause it to have its `fg_bg_id` cleared
  // (verified below by the first "ongoing log").
  service.OnAppEnterForeground(/*force_open_new_log=*/true);
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()));
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  // Stage the next log, which should be the first ongoing log. Check that the
  // log has a `fg_bg_id` value set, and remember it to compare with follow up
  // logs.
  test_log_store->StageNextLog();
  int fg_bg_id1 = GetFgBgId(test_log_store);

  // Send another foreground notification, which will create a second "ongoing
  // log". Since we are already foregrounded (see above), this should not result
  // in a new `fg_bg_id` (verified by the third "ongoing log" below). These
  // duplicate notifications can often happen on platforms like iOS.
  test_log_store->DiscardStagedLog();
  service.OnAppEnterForeground(/*force_open_new_log=*/true);
  test_log_store->StageNextLog();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id1);

  // Close and stage the next log, which is the third "ongoing log". Check that
  // it has the same `fg_bg_id` as the last two logs.
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id1);

  // Simulate backgrounding. The act of backgrounding will create a fourth
  // "ongoing log" -- which should contain the last metrics from when the
  // browser was in the foreground, and hence should have the same `fg_bg_id`
  // as the previous two logs.
  test_log_store->DiscardStagedLog();
  base::UmaHistogramBoolean(kBeforeBackgroundHistogram, true);
  service.OnAppEnterBackground(/*keep_recording_in_background=*/true);
  test_log_store->StageNextLog();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id1);
  EXPECT_EQ(GetSampleCountOfBeforeBackgroundHistogram(test_log_store), 1);

  // Create a fifth then sixth "ongoing log". These logs should only contain
  // metrics from after the browser was backgrounded, and hence have the same
  // `fg_bg_id`, but it should be different than all the previous logs.
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  int fg_bg_id2 = GetFgBgId(test_log_store);
  EXPECT_NE(fg_bg_id2, fg_bg_id1);
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id2);

  // Simulate foregrounding. The act of foregrounding will create a seventh
  // "ongoing log" -- which should contain the last metrics from when the
  // browser was in the background, and hence should have the same `fg_bg_id`
  // as the previous two logs.
  test_log_store->DiscardStagedLog();
  base::UmaHistogramBoolean(kBeforeForegroundHistogram, true);
  service.OnAppEnterForeground(/*force_open_new_log=*/true);
  test_log_store->StageNextLog();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id2);
  EXPECT_EQ(GetSampleCountOfBeforeForegroundHistogram(test_log_store), 1);

  // Lastly, for good measure, create an eight then ninth "ongoing log". These
  // logs should only contain metrics from after the browser was foregrounded,
  // and hence have the same `fg_bg_id`, but it should be different than all the
  // previous logs.
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  int fg_bg_id3 = GetFgBgId(test_log_store);
  EXPECT_NE(fg_bg_id3, fg_bg_id2);
  EXPECT_NE(fg_bg_id3, fg_bg_id1);
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id3);

  // End test and clean up histograms.
  service.Stop();
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kBeforeBackgroundHistogram);
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kBeforeForegroundHistogram);
}

// Verifies that if backgrounding and/or foregrounding happens too early, the
// first log will contain metrics from both background and foreground periods,
// in which case its `fg_bg_id` should be unset.
TEST_F(MetricsServiceTest, FgBgId_BackgroundForegroundBeforeFirstLog) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  MetricsLogStore* test_log_store = service.LogStoreForTest();

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Immediately send a foreground notification to simulate the application
  // being launched. This should not close the current log (since it is too
  // early to do so), and it should not cause it to have its `fg_bg_id` cleared
  // (verified below).
  service.OnAppEnterForeground(/*force_open_new_log=*/true);
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // At this stage, the first log has not been closed yet. Perform background
  // and foreground actions. Since it is too early, these actions should not
  // close a log.
  base::UmaHistogramBoolean(kBeforeBackgroundHistogram, true);
  service.OnAppEnterBackground(/*keep_recording_in_background=*/true);
  base::UmaHistogramBoolean(kBeforeForegroundHistogram, true);
  service.OnAppEnterForeground(/*force_open_new_log=*/true);
  ASSERT_FALSE(test_log_store->has_unsent_logs());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  test_log_store->StageNextLog();

  // The log should contain both histograms, despite being emitted in different
  // background/foreground "periods". For that same reason, the log should not
  // have a `fg_bg_id`.
  EXPECT_EQ(GetSampleCountOfBeforeBackgroundHistogram(test_log_store), 1);
  EXPECT_EQ(GetSampleCountOfBeforeForegroundHistogram(test_log_store), 1);
  ChromeUserMetricsExtension log;
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
  EXPECT_FALSE(log.system_profile().has_fg_bg_id());

  // Logs created after this should have `fg_bg_id` set like usual. Create a
  // second then third "ongoing log" to verify this. These logs should contain
  // metrics from the same foreground "period", and hence have the same
  // `fg_bg_id`.
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  int fg_bg_id = GetFgBgId(test_log_store);
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id);

  // End test and clean up histograms.
  service.Stop();
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kBeforeBackgroundHistogram);
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kBeforeForegroundHistogram);
}

// Certain platforms (iOS, WebView) do not record while in the background, and
// do not close a log when foregrounding. In those cases, logs may contain data
// that were emitted while the browser was in the background and foreground.
// This test verifies that in those scenarios, `fg_bg_id` is unset.
TEST_F(MetricsServiceTest, FgBgId_NoRecordingInBackground) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Immediately send a foreground notification to simulate the application
  // being launched. This should not close the current log (since it is too
  // early to do so, and `force_open_new_log` is set to false), and it should
  // not cause it to have its `fg_bg_id` cleared (verified below).
  service.OnAppEnterForeground(/*force_open_new_log=*/false);
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()));
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  // Stage the next log, which should be the first ongoing log. Check that the
  // log has a `fg_bg_id` value set, and remember it to compare with follow up
  // logs.
  test_log_store->StageNextLog();
  int fg_bg_id1 = GetFgBgId(test_log_store);

  // Send another foreground notification. Since we are already foregrounded
  // (see above), this should not result in a new `fg_bg_id` (verified by the
  // second "ongoing log" below). These duplicate notifications can often happen
  // on platforms like iOS.
  test_log_store->DiscardStagedLog();
  service.OnAppEnterForeground(/*force_open_new_log=*/false);
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Simulate backgrounding. The act of backgrounding will create a second
  // "ongoing log" -- which should contain the last metrics from when the
  // browser was in the foreground, and hence should have the same `fg_bg_id`
  // as the previous log.
  base::UmaHistogramBoolean(kBeforeBackgroundHistogram, true);
  service.OnAppEnterBackground(/*keep_recording_in_background=*/false);
  test_log_store->StageNextLog();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id1);
  EXPECT_EQ(GetSampleCountOfBeforeBackgroundHistogram(test_log_store), 1);
  test_log_store->DiscardStagedLog();

  // Because `keep_recording_in_background` was set to false, logs will not be
  // periodically be created/closed while in the background.

  // Simulate foregrounding. Because `force_open_new_log` is set to false, the
  // act of foregrounding will not create an "ongoing log".
  EXPECT_FALSE(test_log_store->has_unsent_logs());
  base::UmaHistogramBoolean(kBeforeForegroundHistogram, true);
  service.OnAppEnterForeground(/*force_open_new_log=*/false);
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Now that the browser is in the foreground, logs will start periodically
  // being created/closed again. However, the next one may contain metrics from
  // before and after the foreground, and so should not have a `fg_bg_id` value
  // set.
  service.StageCurrentLogForTest();
  EXPECT_EQ(GetSampleCountOfBeforeForegroundHistogram(test_log_store), 1);
  ChromeUserMetricsExtension log;
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &log));
  EXPECT_FALSE(log.system_profile().has_fg_bg_id());

  // For good measure, verify that the logs created after this have a proper
  // `fg_bg_id` value set, but it should be different than the first one.
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  int fg_bg_id2 = GetFgBgId(test_log_store);
  EXPECT_NE(fg_bg_id2, fg_bg_id1);
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(GetFgBgId(test_log_store), fg_bg_id2);

  // End test and clean up histograms.
  service.Stop();
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kBeforeBackgroundHistogram);
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kBeforeForegroundHistogram);
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

INSTANTIATE_TEST_SUITE_P(
    All,
    MetricsServiceTestWithStartupVisibility,
    ::testing::Values(
        StartupVisibilityTestParams{
            .startup_visibility = StartupVisibility::kUnknown,
            .expected_beacon_value = true},
        StartupVisibilityTestParams{
            .startup_visibility = StartupVisibility::kBackground,
            .expected_beacon_value = true},
        StartupVisibilityTestParams{
            .startup_visibility = StartupVisibility::kForeground,
            .expected_beacon_value = false}));

TEST_P(MetricsServiceTestWithStartupVisibility, InitialStabilityLogAfterCrash) {
  base::HistogramTester histogram_tester;
  PrefService* local_state = GetLocalState();
  EnableMetricsReporting();

  // Write a beacon file indicating that Chrome exited uncleanly. Note that the
  // crash streak value is arbitrary.
  const base::FilePath beacon_file_path =
      user_data_dir_path().Append(kCleanExitBeaconFilename);
  ASSERT_TRUE(base::WriteFile(
      beacon_file_path, CleanExitBeacon::CreateBeaconFileContentsForTesting(
                            /*exited_cleanly=*/false, /*crash_streak=*/1)));

  // Set up prefs to simulate restarting after a crash.

  // Save an existing system profile to prefs, to correspond to what would be
  // saved from a previous session.
  TestMetricsServiceClient client;
  const std::string kCrashedVersion = "4.0.321.0-64-devel";
  client.set_version_string(kCrashedVersion);
  TestMetricsLog log("0a94430b-18e5-43c8-a657-580f7e855ce1", 1, &client);
  DelegatingProvider delegating_provider;
  TestMetricsService::RecordCurrentEnvironmentHelper(&log, local_state,
                                                     &delegating_provider);

  // Record stability build time and version from previous session, so that
  // stability metrics (including exited cleanly flag) won't be cleared.
  EnvironmentRecorder(local_state)
      .SetBuildtimeAndVersion(MetricsLog::GetBuildTime(),
                              client.GetVersionString());

  const std::string kCurrentVersion = "5.0.322.0-64-devel";
  client.set_version_string(kCurrentVersion);

  StartupVisibilityTestParams params = GetParam();
  TestMetricsService service(
      GetMetricsStateManager(user_data_dir_path(), params.startup_visibility),
      &client, local_state);
  // Add a provider.
  TestMetricsProvider* test_provider = new TestMetricsProvider();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));
  service.InitializeMetricsRecordingState();

  // Verify that Chrome is (or is not) watching for crashes by checking the
  // beacon value.
  std::string beacon_file_contents;
  ASSERT_TRUE(base::ReadFileToString(beacon_file_path, &beacon_file_contents));
  std::string partial_expected_contents;
#if BUILDFLAG(IS_ANDROID)
  // Whether Chrome is watching for crashes after
  // InitializeMetricsRecordingState() depends on the type of Android Chrome
  // session. See the comments in MetricsService::InitializeMetricsState() for
  // more details.
  const std::string beacon_value = base::ToString(params.expected_beacon_value);
  partial_expected_contents = "exited_cleanly\":" + beacon_value;
#else
  partial_expected_contents = "exited_cleanly\":false";
#endif  // BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(beacon_file_contents.contains(partial_expected_contents));

  // The initial stability log should be generated and persisted in unsent logs.
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  EXPECT_TRUE(test_log_store->has_unsent_logs());
  EXPECT_FALSE(test_log_store->has_staged_log());

  // Ensure that HasPreviousSessionData() is always called on providers,
  // for consistency, even if other conditions already indicate their presence.
  EXPECT_TRUE(test_provider->has_initial_stability_metrics_called());

  // The test provider should have been called upon to provide initial
  // stability and regular stability metrics.
  EXPECT_TRUE(test_provider->provide_initial_stability_metrics_called());
  EXPECT_TRUE(test_provider->provide_stability_metrics_called());

  // The test provider should have been called when the initial stability log
  // was closed.
  EXPECT_TRUE(test_provider->record_initial_histogram_snapshots_called());

  // Stage the log and retrieve it.
  test_log_store->StageNextLog();
  EXPECT_TRUE(test_log_store->has_staged_log());

  ChromeUserMetricsExtension uma_log;
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &uma_log));

  EXPECT_TRUE(uma_log.has_client_id());
  EXPECT_TRUE(uma_log.has_session_id());
  EXPECT_TRUE(uma_log.has_system_profile());
  EXPECT_EQ(0, uma_log.user_action_event_size());
  EXPECT_EQ(0, uma_log.omnibox_event_size());
  CheckForNonStabilityHistograms(uma_log);
  EXPECT_EQ(
      1, GetHistogramSampleCount(uma_log, "UMA.InitialStabilityRecordBeacon"));

  // Verify that the histograms emitted by the test provider made it into the
  // log.
  EXPECT_EQ(GetHistogramSampleCount(uma_log, "TestMetricsProvider.Initial"), 1);
  EXPECT_EQ(GetHistogramSampleCount(uma_log, "TestMetricsProvider.Regular"), 1);

  EXPECT_EQ(kCrashedVersion, uma_log.system_profile().app_version());
  EXPECT_EQ(kCurrentVersion,
            uma_log.system_profile().log_written_by_app_version());

  histogram_tester.ExpectBucketCount("Stability.Counts2",
                                     StabilityEventType::kBrowserCrash, 1);
}

TEST_F(MetricsServiceTest, InitialStabilityLogAfterCrash_NoSavedEnvironment) {
  PrefService* local_state = GetLocalState();
  EnableMetricsReporting();

  // Write a beacon file indicating that Chrome exited uncleanly.
  const base::FilePath beacon_file_path =
      user_data_dir_path().Append(kCleanExitBeaconFilename);
  ASSERT_TRUE(base::WriteFile(
      beacon_file_path, CleanExitBeacon::CreateBeaconFileContentsForTesting(
                            /*exited_cleanly=*/false, /*crash_streak=*/1)));

  TestMetricsServiceClient client;
  client.set_version_string("5.0.322.0-64-devel");

  // Note: We intentionally do NOT save a system profile to prefs.
  EnvironmentRecorder(local_state)
      .SetBuildtimeAndVersion(MetricsLog::GetBuildTime(), "4.0.321.0-64-devel");

  TestMetricsService service(GetMetricsStateManager(), &client, local_state);
  service.InitializeMetricsRecordingState();

  MetricsLogStore* test_log_store = service.LogStoreForTest();
  // Since no saved environment was found, no initial stability log should be
  // generated.
  EXPECT_FALSE(test_log_store->has_unsent_logs());
}

TEST_F(MetricsServiceTest, InitialStabilityLogAfterCrash_VersionMismatch) {
  PrefService* local_state = GetLocalState();
  EnableMetricsReporting();

  // Write a beacon file indicating that Chrome exited uncleanly.
  const base::FilePath beacon_file_path =
      user_data_dir_path().Append(kCleanExitBeaconFilename);
  ASSERT_TRUE(base::WriteFile(
      beacon_file_path, CleanExitBeacon::CreateBeaconFileContentsForTesting(
                            /*exited_cleanly=*/false, /*crash_streak=*/1)));

  TestMetricsServiceClient client;

  // 1. Save a system profile corresponding to an older version (V1).
  client.set_version_string("3.0.320.0-64-devel");
  TestMetricsLog log("0a94430b-18e5-43c8-a657-580f7e855ce1", 1, &client);
  DelegatingProvider delegating_provider;
  TestMetricsService::RecordCurrentEnvironmentHelper(&log, local_state,
                                                     &delegating_provider);

  // 2. But the last run of the browser was actually on V2. It crashed before
  // it could save a new system profile.
  EnvironmentRecorder(local_state)
      .SetBuildtimeAndVersion(MetricsLog::GetBuildTime(), "4.0.321.0-64-devel");

  // 3. Now we are launching V3.
  client.set_version_string("5.0.322.0-64-devel");

  TestMetricsService service(GetMetricsStateManager(), &client, local_state);
  service.InitializeMetricsRecordingState();

  MetricsLogStore* test_log_store = service.LogStoreForTest();
  // Since the saved system profile's version (V1) does not match the version
  // of the previous session (V2), it should abort generating the log to avoid
  // misattribution.
  EXPECT_FALSE(test_log_store->has_unsent_logs());
}

#if BUILDFLAG(IS_WIN)
TEST_F(MetricsServiceTest, SystemCrashRecordedAfterInitialization) {
  EnableMetricsReporting();
  ASSERT_TRUE(
      base::WriteFile(user_data_dir_path().Append(kCleanExitBeaconFilename),
                      CleanExitBeacon::CreateBeaconFileContentsForTesting(
                          /*exited_cleanly=*/false, /*crash_streak=*/1)));

  PrefService* local_state = GetLocalState();
  local_state->SetTime(prefs::kStabilityBrowserLastLiveTimeStamp,
                       base::Time::Now());
  TestMetricsServiceClient client;
  EnvironmentRecorder(local_state)
      .SetBuildtimeAndVersion(MetricsLog::GetBuildTime(),
                              client.GetVersionString());
  TestMetricsService service(GetMetricsStateManager(user_data_dir_path()),
                             &client, local_state);
  service.stability_metrics_provider_
      ->SetIsUncleanSystemSessionCallbackForTesting(
          base::BindRepeating([](base::Time) { return true; }));
  service.InitializeMetricsRecordingState();

  EXPECT_EQ(0, local_state->GetInteger(prefs::kStabilitySystemCrashCount));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return local_state->GetInteger(prefs::kStabilitySystemCrashCount) == 1;
  }));
  EXPECT_EQ(1, local_state->GetInteger(prefs::kStabilitySystemCrashCount));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(MetricsServiceTest, InitialLogsHaveOnDidCreateMetricsLogHistograms) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Create a provider that will log to |kOnDidCreateMetricsLogHistogramName|
  // in OnDidCreateMetricsLog()
  auto* test_provider = new TestMetricsProviderForOnDidCreateMetricsLog();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log. Also verify that the test provider
  // was called when closing the log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  EXPECT_TRUE(test_provider->record_histogram_snapshots_called());

  MetricsLogStore* test_log_store = service.LogStoreForTest();

  // Stage the next log, which should be the first ongoing log.
  // Check that it has one sample in |kOnDidCreateMetricsLogHistogramName|.
  test_log_store->StageNextLog();
  EXPECT_EQ(1, GetSampleCountOfOnDidCreateLogHistogram(test_log_store));

  // Discard the staged log and close and stage the next log, which is the
  // second "ongoing log".
  // Check that it has one sample in |kOnDidCreateMetricsLogHistogramName|.
  // Also verify that the test provider was called when closing the new log.
  test_provider->set_record_histogram_snapshots_called(false);
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(1, GetSampleCountOfOnDidCreateLogHistogram(test_log_store));
  EXPECT_TRUE(test_provider->record_histogram_snapshots_called());

  // Check one more log for good measure.
  test_provider->set_record_histogram_snapshots_called(false);
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(1, GetSampleCountOfOnDidCreateLogHistogram(test_log_store));
  EXPECT_TRUE(test_provider->record_histogram_snapshots_called());

  service.Stop();

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting(
      kOnDidCreateMetricsLogHistogramName);
}

TEST_F(MetricsServiceTest, MarkCurrentHistogramsAsReported) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Emit to histogram |Test.Before.Histogram|.
  ASSERT_FALSE(HistogramExists("Test.Before.Histogram"));
  base::UmaHistogramBoolean("Test.Before.Histogram", true);
  ASSERT_TRUE(HistogramExists("Test.Before.Histogram"));

  // Mark histogram data that has been collected until now (in particular, the
  // |Test.Before.Histogram| sample) as reported.
  service.MarkCurrentHistogramsAsReported();

  // Emit to histogram |Test.After.Histogram|.
  ASSERT_FALSE(HistogramExists("Test.After.Histogram"));
  base::UmaHistogramBoolean("Test.After.Histogram", true);
  ASSERT_TRUE(HistogramExists("Test.After.Histogram"));

  // Verify that the |Test.Before.Histogram| sample was marked as reported, and
  // is not included in the next snapshot.
  EXPECT_EQ(0, GetHistogramDeltaTotalCount("Test.Before.Histogram"));
  // Verify that the |Test.After.Histogram| sample was not marked as reported,
  // and is included in the next snapshot.
  EXPECT_EQ(1, GetHistogramDeltaTotalCount("Test.After.Histogram"));

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting("Test.Before.Histogram");
  base::StatisticsRecorder::ForgetHistogramForTesting("Test.After.Histogram");
}

TEST_F(MetricsServiceTest, LogHasUserActions) {
  // This test verifies that user actions are properly captured in UMA logs.
  // In particular, it checks that the first log has actions, a behavior that
  // was buggy in the past, plus additional checks for subsequent logs with
  // different numbers of actions.
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();

  // Start() will create an initial log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  base::RecordAction(base::UserMetricsAction("TestAction"));
  base::RecordAction(base::UserMetricsAction("TestAction"));
  base::RecordAction(base::UserMetricsAction("DifferentAction"));

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  MetricsLogStore* test_log_store = service.LogStoreForTest();

  // Stage the next log, which should be the initial metrics log.
  test_log_store->StageNextLog();
  EXPECT_EQ(3, GetNumberOfUserActions(test_log_store));

  // Log another action.
  base::RecordAction(base::UserMetricsAction("TestAction"));
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(1, GetNumberOfUserActions(test_log_store));

  // Check a log with no actions.
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(0, GetNumberOfUserActions(test_log_store));

  // And another one with a couple.
  base::RecordAction(base::UserMetricsAction("TestAction"));
  base::RecordAction(base::UserMetricsAction("TestAction"));
  test_log_store->DiscardStagedLog();
  service.StageCurrentLogForTest();
  EXPECT_EQ(2, GetNumberOfUserActions(test_log_store));
}

TEST_F(MetricsServiceTest, FirstLogCreatedBeforeUnsentLogsSent) {
  // This test checks that we will create and serialize the first ongoing log
  // before starting to send unsent logs from the past session. The latter is
  // simulated by injecting some fake ongoing logs into the MetricsLogStore.
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  MetricsLogStore* test_log_store = service.LogStoreForTest();

  // Set up the log store with an existing fake log entry. The string content
  // is never deserialized to proto, so we're just passing some dummy content.
  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(0u, test_log_store->ongoing_log_count());
  test_log_store->StoreLog("blah_blah", MetricsLog::ONGOING_LOG, LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  // Note: |initial_log_count()| refers to initial stability logs, so the above
  // log is counted an ongoing log (per its type).
  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(1u, test_log_store->ongoing_log_count());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  // When the init task is complete, the first ongoing log should be created
  // and added to the ongoing logs.
  EXPECT_EQ(0u, test_log_store->initial_log_count());
  EXPECT_EQ(2u, test_log_store->ongoing_log_count());
}

// Verify that calling StartOutOfBandUploadIfPossible() triggers an upload when
// called after the initial ongoing logs have been uploaded.
TEST_F(MetricsServiceTest, OutOfBandLogUpload) {
  // Initial set-up.
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Fast forward the time by `initialization_delay`, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  // Fast forward the time so that the upload loop starts uploading logs.
  base::TimeDelta unsent_log_interval =
      MetricsUploadScheduler::GetUnsentLogsInterval();
  task_environment_.FastForwardBy(unsent_log_interval);
  EXPECT_TRUE(client.uploader()->is_uploading());
  client.uploader()->CompleteUpload(200);

  // Assert that the uploader is no longer uploading, and then trigger an
  // upload.
  EXPECT_FALSE(client.uploader()->is_uploading());
  EXPECT_EQ(MetricsService::RotateUmaLogResult::kSuccess,
            service.StartOutOfBandUploadIfPossible(
                MetricsService::OutOfBandUploadPasskey()));

  // Fast forward the time so that the upload loop starts uploading logs.
  task_environment_.FastForwardBy(unsent_log_interval);
  EXPECT_TRUE(client.uploader()->is_uploading());
  client.uploader()->CompleteUpload(200);
}

// Verify that calling RotateUmaLogForRuntimeMutability() closes the current log
// and opens a new one when called after logs have started being sent, and is a
// no-op if called too early. Also verify ShouldDelayRuntimeMutability() across
// recording states and log rotation lifecycle states.
TEST_F(MetricsServiceTest, RotateUmaLogForRuntimeMutability) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();

  // Before Start(), recording is not active, so ShouldDelayRuntimeMutability()
  // should return false.
  ASSERT_FALSE(service.recording_active());
  EXPECT_FALSE(service.ShouldDelayRuntimeMutability(
      MetricsService::GetRuntimeMutabilityPassKeyForTesting()));

  service.Start();
  ASSERT_TRUE(service.recording_active());
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  base::HistogramTester histogram_tester;

  // Calling RotateUmaLogForRuntimeMutability() before logs have started being
  // sent (ShouldDelayRuntimeMutability() is true) should be a no-op.
  EXPECT_TRUE(service.ShouldDelayRuntimeMutability(
      MetricsService::GetRuntimeMutabilityPassKeyForTesting()));
  EXPECT_EQ(MetricsService::RotateUmaLogResult::kTooEarly,
            service.RotateUmaLogForRuntimeMutability(
                MetricsService::GetRuntimeMutabilityPassKeyForTesting()));
  EXPECT_FALSE(service.LogStoreForTest()->has_unsent_logs());
  histogram_tester.ExpectTotalCount(
      "UMA.MetricsService.PushPendingLogsToPersistentStorageReason", 0);

  // Fast forward the time until the initial init tasks run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());
  EXPECT_TRUE(service.ShouldDelayRuntimeMutability(
      MetricsService::GetRuntimeMutabilityPassKeyForTesting()));

  // Fast forward until MetricsRotationScheduler completes the first ongoing
  // log.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  EXPECT_FALSE(service.ShouldDelayRuntimeMutability(
      MetricsService::GetRuntimeMutabilityPassKeyForTesting()));

  // Stage and discard the first ongoing log.
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  test_log_store->StageNextLog();
  test_log_store->DiscardStagedLog();
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Calling RotateUmaLogForRuntimeMutability() should now push the current log
  // to persistent storage and open a new log.
  EXPECT_EQ(MetricsService::RotateUmaLogResult::kSuccess,
            service.RotateUmaLogForRuntimeMutability(
                MetricsService::GetRuntimeMutabilityPassKeyForTesting()));
  EXPECT_TRUE(test_log_store->has_unsent_logs());
  histogram_tester.ExpectUniqueSample(
      "UMA.MetricsService.PushPendingLogsToPersistentStorageReason",
      MetricsLogsEventManager::CreateReason::kRuntimeMutability, 1);

  // Stage and discard the log that was closed by
  // RotateUmaLogForRuntimeMutability().
  test_log_store->StageNextLog();
  test_log_store->DiscardStagedLog();
  EXPECT_FALSE(test_log_store->has_unsent_logs());

  // Verify that a new log is open by staging the current log.
  service.StageCurrentLogForTest();
  EXPECT_TRUE(test_log_store->has_unsent_logs());
}

TEST_F(MetricsServiceTest,
       MetricsProviderOnRecordingDisabledCalledOnInitialStop) {
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  TestMetricsProvider* test_provider = new TestMetricsProvider();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();
  service.Stop();

  EXPECT_TRUE(test_provider->on_recording_disabled_called());
}

TEST_F(MetricsServiceTest, MetricsProvidersInitialized) {
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  TestMetricsProvider* test_provider = new TestMetricsProvider();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();

  EXPECT_TRUE(test_provider->init_called());
}

// Verify that FieldTrials activated by a MetricsProvider are reported by the
// FieldTrialsProvider.
TEST_F(MetricsServiceTest, ActiveFieldTrialsReported) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  // Set up FieldTrials.
  const std::string trial_name1 = "CoffeeExperiment";
  const std::string group_name1 = "Free";
  base::FieldTrial* trial1 =
      base::FieldTrialList::CreateFieldTrial(trial_name1, group_name1);

  const std::string trial_name2 = "DonutExperiment";
  const std::string group_name2 = "MapleBacon";
  base::FieldTrial* trial2 =
      base::FieldTrialList::CreateFieldTrial(trial_name2, group_name2);

  service.RegisterMetricsProvider(
      std::make_unique<ExperimentTestMetricsProvider>(trial1, trial2));

  service.InitializeMetricsRecordingState();
  service.Start();
  service.StageCurrentLogForTest();

  MetricsLogStore* test_log_store = service.LogStoreForTest();
  ChromeUserMetricsExtension uma_log;
  EXPECT_TRUE(DecodeLogDataToProto(test_log_store->staged_log(), &uma_log));

  // Verify that the reported FieldTrial IDs are for the trial set up by this
  // test.
  EXPECT_TRUE(
      IsFieldTrialPresent(uma_log.system_profile(), trial_name1, group_name1));
  EXPECT_TRUE(
      IsFieldTrialPresent(uma_log.system_profile(), trial_name2, group_name2));
}

TEST_F(MetricsServiceTest, SystemProfileDataProvidedOnEnableRecording) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  TestMetricsProvider* test_provider = new TestMetricsProvider();
  service.RegisterMetricsProvider(
      std::unique_ptr<MetricsProvider>(test_provider));

  service.InitializeMetricsRecordingState();

  // ProvideSystemProfileMetrics() shouldn't be called initially.
  EXPECT_FALSE(test_provider->provide_system_profile_metrics_called());
  EXPECT_FALSE(service.persistent_system_profile_provided());

  service.Start();

  // Start should call ProvideSystemProfileMetrics().
  EXPECT_TRUE(test_provider->provide_system_profile_metrics_called());
  EXPECT_TRUE(service.persistent_system_profile_provided());
  EXPECT_FALSE(service.persistent_system_profile_complete());
}

TEST_F(MetricsServiceTest,
       RecordCurrentEnvironmentStripsIdentifiersForCrashReporting) {
  EnableMetricsReporting();
  GetMetricsStateManager()->ForceClientIdCreation();
  GetLocalState()->SetInteger(prefs::kClonedResetCount, 1);
  GetLocalState()->SetInt64(prefs::kFirstClonedResetTimestamp, 3600);
  GetLocalState()->SetInt64(prefs::kLastClonedResetTimestamp, 7200);

  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();

  std::unique_ptr<MetricsLog> log =
      service.CreateLogForTesting(MetricsLog::ONGOING_LOG);
  log->uma_proto()->mutable_system_profile()->set_fg_bg_id(42);

  service.RecordCurrentEnvironment(log.get(), /*complete=*/true);

  const SystemProfileProto& log_profile = log->uma_proto()->system_profile();
  ASSERT_TRUE(log_profile.has_client_uuid());
  ASSERT_TRUE(log_profile.has_cloned_install_info());
  ASSERT_TRUE(log_profile.has_session_hash());
  ASSERT_TRUE(log_profile.has_fg_bg_id());

  // Local State prefs and persistent system profile must keep UMA identifiers.
  std::string decoded_prefs_proto;
  ASSERT_TRUE(base::Base64Decode(
      GetLocalState()->GetString(prefs::kStabilitySavedSystemProfile),
      &decoded_prefs_proto));
  SystemProfileProto prefs_profile;
  ASSERT_TRUE(prefs_profile.ParseFromString(decoded_prefs_proto));
  EXPECT_EQ(log_profile.client_uuid(), prefs_profile.client_uuid());
  EXPECT_TRUE(prefs_profile.has_cloned_install_info());
  EXPECT_EQ(1, prefs_profile.cloned_install_info().count());
  EXPECT_EQ(log_profile.session_hash(), prefs_profile.session_hash());
  EXPECT_EQ(log_profile.fg_bg_id(), prefs_profile.fg_bg_id());

  ASSERT_TRUE(service.persistent_system_profile_provided());
  SystemProfileProto persistent_profile;
  ASSERT_TRUE(
      persistent_profile.ParseFromString(service.persistent_system_profile()));
  EXPECT_EQ(log_profile.client_uuid(), persistent_profile.client_uuid());
  EXPECT_TRUE(persistent_profile.has_cloned_install_info());
  EXPECT_EQ(1, persistent_profile.cloned_install_info().count());
  EXPECT_EQ(log_profile.session_hash(), persistent_profile.session_hash());
  EXPECT_EQ(log_profile.fg_bg_id(), persistent_profile.fg_bg_id());

  // Crash reporting environment passed to OnEnvironmentUpdate() must strip all
  // UMA client and session identifiers while preserving other fields.
  ASSERT_FALSE(client.last_environment_for_crash_reporting().empty());
  SystemProfileProto crash_profile;
  ASSERT_TRUE(crash_profile.ParseFromString(
      client.last_environment_for_crash_reporting()));
  EXPECT_FALSE(crash_profile.has_client_uuid());
  EXPECT_FALSE(crash_profile.has_cloned_install_info());
  EXPECT_FALSE(crash_profile.has_session_hash());
  EXPECT_FALSE(crash_profile.has_fg_bg_id());
  EXPECT_EQ(client.GetVersionString(), crash_profile.app_version());
  EXPECT_EQ(client.GetChannel(), crash_profile.channel());
  EXPECT_EQ(TestMetricsServiceClient::kBrandForTesting,
            crash_profile.brand_code());
}

// Verify that the two separate MetricsSchedulers (MetricsRotationScheduler and
// MetricsUploadScheduler) function together properly.
TEST_F(MetricsServiceTest, SplitRotation) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log. The independent-metrics upload job
  // will be started and always be a task. This should also mark the rotation
  // scheduler as idle, so that the next time we attempt to create a log, we
  // return early (and don't create a log).
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  MetricsLogStore* log_store = service.LogStoreForTest();
  EXPECT_FALSE(log_store->has_unsent_logs());
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  EXPECT_TRUE(log_store->has_unsent_logs());
  EXPECT_EQ(1U, log_store->ongoing_log_count());

  // There should be three (delayed) tasks: one for querying independent logs
  // from metrics providers, one for uploading the unsent log, and one for
  // creating the next log.
  EXPECT_EQ(3U, task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the upload loop starts uploading logs.
  base::TimeDelta unsent_log_interval =
      MetricsUploadScheduler::GetUnsentLogsInterval();
  task_environment_.FastForwardBy(unsent_log_interval);
  EXPECT_TRUE(client.uploader()->is_uploading());
  // There should be two (delayed) tasks: one for querying independent logs from
  // metrics providers, and one for creating the next log. I.e., the task to
  // upload a log should be running, and should not be in the task queue
  // anymore. The uploading of this log will only be completed later on in order
  // to simulate an edge case here.
  EXPECT_EQ(2U, task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the task to create another log is run. This
  // time, however, it should return early due to being idle (i.e., not create a
  // log), and it should not post another task to create another log. I.e.,
  // there should only be one (delayed) task: one for querying independent logs
  // from metrics providers.
  // Note: The log is only created after |rotation_scheduler_interval| seconds,
  // and since we already fast forwarded by |unsent_log_interval| once, we only
  // need to fast forward by
  // |rotation_scheduler_interval| - |unsent_log_interval|.
  base::TimeDelta rotation_scheduler_interval = client.GetUploadInterval();
  task_environment_.FastForwardBy(rotation_scheduler_interval -
                                  unsent_log_interval);
  EXPECT_EQ(1U, log_store->ongoing_log_count());
  EXPECT_EQ(1U, task_environment_.GetPendingMainThreadTaskCount());

  // Simulate completing the upload. Since there is no other log to be uploaded,
  // no task should be re-posted. I.e., there should only be one (delayed)
  // task: one for querying independent logs from metrics providers.
  client.uploader()->CompleteUpload(200);
  EXPECT_FALSE(client.uploader()->is_uploading());
  EXPECT_FALSE(log_store->has_unsent_logs());
  EXPECT_EQ(1U, task_environment_.GetPendingMainThreadTaskCount());

  // Simulate interacting with the browser, which should 1) set the rotation
  // scheduler to not idle, 2) queue a task to upload the next log (if there is
  // one), and 3) queue a task to create the next log. I.e., there should be
  // three (delayed) tasks: one for querying independent logs from metrics
  // providers, one for uploading an unsent log, and one for creating the next
  // log.
  service.OnApplicationNotIdle();
  EXPECT_EQ(3U, task_environment_.GetPendingMainThreadTaskCount());

  // We now simulate a more common scenario.

  // Fast forward the time so that the task to upload a log runs. Since there
  // should be no logs, it should return early, and not re-post a task. I.e.,
  // there should be two tasks: one for querying independent logs from metrics
  // providers, and one for creating the next log.
  task_environment_.FastForwardBy(unsent_log_interval);
  EXPECT_FALSE(client.uploader()->is_uploading());
  EXPECT_FALSE(log_store->has_unsent_logs());
  EXPECT_EQ(2U, task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the next log is created. It should re-post
  // a task to create a new log, and should also re-start the upload scheduler.
  // I.e., there should be three (delayed) tasks: one for querying independent
  // logs from metrics providers, one for uploading an unsent log, and one for
  // creating the next log.
  // Note: The log is only created after |rotation_scheduler_interval| seconds,
  // and since we already fast forwarded by |unsent_log_interval| once, we only
  // need to fast forward by
  // |rotation_scheduler_interval| - |unsent_log_interval|.
  task_environment_.FastForwardBy(rotation_scheduler_interval -
                                  unsent_log_interval);
  EXPECT_TRUE(log_store->has_unsent_logs());
  EXPECT_EQ(3U, task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the task to upload a log runs.
  task_environment_.FastForwardBy(unsent_log_interval);
  EXPECT_TRUE(client.uploader()->is_uploading());
  // There should be two (delayed) tasks: one for querying independent logs from
  // metrics providers, and one for creating the next log. I.e., the task to
  // upload a log should be running, and should not be in the task queue
  // anymore.
  EXPECT_EQ(2U, task_environment_.GetPendingMainThreadTaskCount());

  // Simulate completing the upload. However, before doing so, add a dummy log
  // in order to test that when the upload task completes, if it detects another
  // log, it will re-post a task to upload the next log. I.e., after uploading
  // the log, there should be three (delayed) tasks: one for querying
  // independent logs from metrics providers, one for uploading an unsent log,
  // and one for creating the next log.
  log_store->StoreLog("dummy log", MetricsLog::LogType::ONGOING_LOG,
                      LogMetadata(),
                      MetricsLogsEventManager::CreateReason::kUnknown);
  EXPECT_EQ(2U, log_store->ongoing_log_count());
  client.uploader()->CompleteUpload(200);
  EXPECT_FALSE(client.uploader()->is_uploading());
  EXPECT_EQ(1U, log_store->ongoing_log_count());
  EXPECT_EQ(3U, task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the task to upload a log runs.
  task_environment_.FastForwardBy(unsent_log_interval);
  EXPECT_TRUE(client.uploader()->is_uploading());
  // There should be two (delayed) tasks: one for querying independent logs from
  // metrics providers, and one for creating the next log. I.e., the task to
  // upload a log should be running, and should not be in the task queue
  // anymore.
  EXPECT_EQ(2U, task_environment_.GetPendingMainThreadTaskCount());

  // Simulate completing the upload. Since there is no other log to be uploaded,
  // no task should be posted. I.e., there should only be two (delayed) tasks:
  // one for querying independent logs from metrics providers, and one.
  client.uploader()->CompleteUpload(200);
  EXPECT_FALSE(client.uploader()->is_uploading());
  EXPECT_FALSE(log_store->has_unsent_logs());
  EXPECT_EQ(2U, task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the task to create another log is run. It
  // should return early due to being idle (i.e., not create a log), and it
  // should not post another task to create another log. I.e., there should only
  // be one (delayed) task: one for querying independent logs from metrics
  // providers.
  // Note: The log is only created after |rotation_scheduler_interval| seconds,
  // and since we already fast forwarded by |unsent_log_interval| twice, we only
  // need to fast forward by
  // |rotation_scheduler_interval| - 2 * |unsent_log_interval|.
  task_environment_.FastForwardBy(rotation_scheduler_interval -
                                  2 * unsent_log_interval);
  EXPECT_FALSE(log_store->has_unsent_logs());
  EXPECT_EQ(1U, task_environment_.GetPendingMainThreadTaskCount());
}

TEST_F(MetricsServiceTest, LastLiveTimestamp) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  base::Time initial_last_live_time =
      GetLocalState()->GetTime(prefs::kStabilityBrowserLastLiveTimeStamp);

  service.InitializeMetricsRecordingState();
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log. Also verify that the test provider
  // was called when closing the log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  size_t num_pending_tasks = task_environment_.GetPendingMainThreadTaskCount();

  service.StartUpdatingLastLiveTimestamp();

  // Starting the update sequence should not write anything, but should
  // set up for a later write.
  EXPECT_EQ(
      initial_last_live_time,
      GetLocalState()->GetTime(prefs::kStabilityBrowserLastLiveTimeStamp));
  EXPECT_EQ(num_pending_tasks + 1,
            task_environment_.GetPendingMainThreadTaskCount());

  // Fast forward the time so that the task to update the "last alive timestamp"
  // runs.
  task_environment_.FastForwardBy(service.GetUpdateLastAliveTimestampDelay());

  // Verify that the time has updated in local state.
  base::Time updated_last_live_time =
      GetLocalState()->GetTime(prefs::kStabilityBrowserLastLiveTimeStamp);
  EXPECT_LT(initial_last_live_time, updated_last_live_time);

  // Double check that an update was scheduled again.
  task_environment_.FastForwardBy(service.GetUpdateLastAliveTimestampDelay());
  EXPECT_LT(
      updated_last_live_time,
      GetLocalState()->GetTime(prefs::kStabilityBrowserLastLiveTimeStamp));
}

// Verifies that when a cloned install is detected, logs are purged.
TEST_F(MetricsServiceTest, PurgeLogsOnClonedInstallDetected) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();

  // Store various logs.
  MetricsLogStore* test_log_store = service.LogStoreForTest();
  test_log_store->StoreLog("dummy log data", MetricsLog::ONGOING_LOG,
                           LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  test_log_store->StageNextLog();
  test_log_store->StoreLog("more dummy log data", MetricsLog::ONGOING_LOG,
                           LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  test_log_store->StoreLog("dummy stability log",
                           MetricsLog::INITIAL_STABILITY_LOG, LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  test_log_store->SetAlternateOngoingLogStore(InitializeTestLogStoreAndGet());
  test_log_store->StoreLog("dummy log for alternate ongoing log store",
                           MetricsLog::ONGOING_LOG, LogMetadata(),
                           MetricsLogsEventManager::CreateReason::kUnknown);
  EXPECT_TRUE(test_log_store->has_staged_log());
  EXPECT_TRUE(test_log_store->has_unsent_logs());

  ClonedInstallDetector* cloned_install_detector =
      GetMetricsStateManager()->cloned_install_detector_for_testing();

  static constexpr char kTestRawId[] = "test";
  // Hashed machine id for |kTestRawId|.
  static constexpr int kTestHashedId = 2216819;

  // Save a machine id that will not cause a clone to be detected.
  GetLocalState()->SetInteger(prefs::kMetricsMachineId, kTestHashedId);
  cloned_install_detector->SaveMachineId(GetLocalState(), base::Time::Now(),
                                         kTestRawId);
  // Verify that the logs are still present.
  EXPECT_TRUE(test_log_store->has_staged_log());
  EXPECT_TRUE(test_log_store->has_unsent_logs());

  // Save a machine id that will cause a clone to be detected.
  GetLocalState()->SetInteger(prefs::kMetricsMachineId, kTestHashedId + 1);
  cloned_install_detector->SaveMachineId(GetLocalState(), base::Time::Now(),
                                         kTestRawId);
  // Verify that the logs were purged.
  EXPECT_FALSE(test_log_store->has_staged_log());
  EXPECT_FALSE(test_log_store->has_unsent_logs());
}

// Verifies that opting out while `IsTooEarlyToCloseLog()` is true and opting
// back in during the same session replaces the stale `current_log_` stamped
// with the old client ID rather than pairing the newly rolled birth-year offset
// with the old suppressed client ID.
TEST_F(MetricsServiceTest, EarlyOptOutAndReOptInReplacesStaleCurrentLog) {
  constexpr char kRecoveredClientId[] = "11111111-1111-4111-8111-111111111111";
  GetLocalState()->SetString(prefs::kMetricsClientID, kRecoveredClientId);
  GetLocalState()->SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset,
                              BirthYearOffsetState::kUnavailableValue);

  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();

  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());
  ASSERT_EQ(kRecoveredClientId, service.GetClientId());
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(MetricsLog::Hash(kRecoveredClientId),
            service.GetCurrentLogForTest()->uma_proto()->client_id());
  EXPECT_EQ(BirthYearOffsetState::kUnavailableValue,
            GetLocalState()->GetInteger(
                prefs::kMetricsUserDemographicsBirthYearOffset));

  // Opt out before `SENDING_LOGS` (`IsTooEarlyToCloseLog()` is true), mirroring
  // MetricsServicesManager clearing `kMetricsClientID` and stopping the
  // service.
  SetMetricsReporting(false);
  GetLocalState()->ClearPref(prefs::kMetricsClientID);
  service.Stop();

  // `current_log_` stayed open because it was too early to close logs.
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(MetricsLog::Hash(kRecoveredClientId),
            service.GetCurrentLogForTest()->uma_proto()->client_id());
  EXPECT_EQ(BirthYearOffsetState::kUnavailableValue,
            GetLocalState()->GetInteger(
                prefs::kMetricsUserDemographicsBirthYearOffset));

  // Re-opt-in in the same session: a fresh client ID and birth-year offset are
  // minted, and `current_log_` must be replaced so it carries the new ID.
  EnableMetricsReporting();
  service.Start();

  const std::string new_client_id = service.GetClientId();
  EXPECT_FALSE(new_client_id.empty());
  EXPECT_NE(kRecoveredClientId, new_client_id);
  const int offset = GetLocalState()->GetInteger(
      prefs::kMetricsUserDemographicsBirthYearOffset);
  EXPECT_GE(offset, -BirthYearOffsetState::kRange);
  EXPECT_LE(offset, BirthYearOffsetState::kRange);
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(MetricsLog::Hash(new_client_id),
            service.GetCurrentLogForTest()->uma_proto()->client_id());
}

// Verifies that opting out after `SENDING_LOGS` closes the current log under
// the old suppressed client ID while keeping suppression intact and without
// rolling a birth-year offset during `CloseCurrentLog()`.
TEST_F(MetricsServiceTest,
       OptOutAfterSendingLogsClosesLogWithoutRollingOffset) {
  class BirthYearOffsetObserverProvider : public TestMetricsProvider {
   public:
    explicit BirthYearOffsetObserverProvider(PrefService* local_state)
        : local_state_(local_state) {}

    void ProvideCurrentSessionData(
        ChromeUserMetricsExtension* uma_proto) override {
      TestMetricsProvider::ProvideCurrentSessionData(uma_proto);
      ++provide_calls_;
      last_offset_ = local_state_->GetInteger(
          prefs::kMetricsUserDemographicsBirthYearOffset);
    }

    int provide_calls() const { return provide_calls_; }
    int last_offset() const { return last_offset_; }

   private:
    raw_ptr<PrefService> local_state_;
    int provide_calls_ = 0;
    int last_offset_ = 0;
  };

  constexpr char kRecoveredClientId[] = "11111111-1111-4111-8111-111111111111";
  GetLocalState()->SetString(prefs::kMetricsClientID, kRecoveredClientId);
  GetLocalState()->SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset,
                              BirthYearOffsetState::kUnavailableValue);

  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  auto provider =
      std::make_unique<BirthYearOffsetObserverProvider>(GetLocalState());
  BirthYearOffsetObserverProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));
  service.InitializeMetricsRecordingState();
  service.Start();

  // Advance to `SENDING_LOGS` so opt-out closes `current_log_`.
  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  ASSERT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  const int calls_before_opt_out = provider_ptr->provide_calls();

  // Opt out after `SENDING_LOGS`: `Stop()` calls `DisableRecording()` ->
  // `PushPendingLogsToPersistentStorage()` -> `CloseCurrentLog()`.
  GetLocalState()->ClearPref(prefs::kMetricsClientID);
  SetMetricsReporting(false);
  service.Stop();

  EXPECT_EQ(calls_before_opt_out + 1, provider_ptr->provide_calls());
  EXPECT_EQ(BirthYearOffsetState::kUnavailableValue,
            provider_ptr->last_offset());
  EXPECT_EQ(BirthYearOffsetState::kUnavailableValue,
            GetLocalState()->GetInteger(
                prefs::kMetricsUserDemographicsBirthYearOffset));
  EXPECT_EQ(nullptr, service.GetCurrentLogForTest());

  // Decode the final closed log and confirm it carries the old client ID.
  MetricsLogStore* log_store = service.LogStoreForTest();
  ASSERT_TRUE(log_store->has_unsent_logs());
  ChromeUserMetricsExtension last_log;
  while (log_store->has_unsent_logs()) {
    log_store->StageNextLog();
    ASSERT_TRUE(DecodeLogDataToProto(log_store->staged_log(), &last_log));
    log_store->DiscardStagedLog();
  }
  EXPECT_EQ(MetricsLog::Hash(kRecoveredClientId), last_log.client_id());
}

TEST_F(MetricsServiceTest, ClearLogRecordAndSessionIdPrefsResetsOnReEnable) {
  GetLocalState()->SetInteger(prefs::kMetricsLogRecordId, 42);
  GetLocalState()->SetInteger(prefs::kMetricsLogFinalizedRecordId, 41);
  GetLocalState()->SetInteger(prefs::kMetricsSessionID, 10);

  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();

  ASSERT_TRUE(service.recording_active());
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(11, service.GetCurrentLogForTest()->uma_proto()->session_id());

  // Simulate opt-out while `IsTooEarlyToCloseLog()` keeps `current_log_` open:
  // stop recording and clear log record and session IDs, keeping the same
  // client ID to verify `current_log_` is still replaced when `session_id` was
  // reset.
  service.Stop();
  service.ClearLogRecordAndSessionIdPrefs();
  EXPECT_TRUE(GetLocalState()
                  ->FindPreference(prefs::kMetricsLogRecordId)
                  ->IsDefaultValue());
  EXPECT_TRUE(GetLocalState()
                  ->FindPreference(prefs::kMetricsLogFinalizedRecordId)
                  ->IsDefaultValue());
  EXPECT_TRUE(GetLocalState()
                  ->FindPreference(prefs::kMetricsSessionID)
                  ->IsDefaultValue());

  // Re-enabling recording in the same session must discard the stale open log,
  // start at session_id 0, and persist it.
  service.Start();
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(0, service.GetCurrentLogForTest()->uma_proto()->session_id());
  EXPECT_EQ(1, service.GetCurrentLogForTest()->uma_proto()->record_id());
  EXPECT_EQ(0, GetLocalState()->GetInteger(prefs::kMetricsSessionID));
}

TEST_F(MetricsServiceTest,
       PrepareProviderMetricsStopsOnOptOutAndDiscardsInFlightLog) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  auto provider = std::make_unique<DeferredIndependentMetricsProvider>();
  DeferredIndependentMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));

  service.InitializeMetricsRecordingState();
  service.Start();

  // Fast-forward to trigger PrepareProviderMetricsTask().
  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(2 * initialization_delay);
  ASSERT_EQ(1, provider_ptr->has_independent_metrics_calls());
  ASSERT_EQ(1, provider_ptr->provide_independent_metrics_calls());
  ASSERT_TRUE(provider_ptr->HasPendingDoneCallback());

  // Stop and purge while the independent metrics load is in flight.
  service.Stop();
  service.Purge();

  // Complete the in-flight independent metrics load; it must be discarded.
  provider_ptr->RunPendingDoneCallback(true);
  EXPECT_FALSE(service.has_unsent_logs());

  // Advancing past both the 5s and 15m intervals must not poll providers while
  // recording is inactive.
  task_environment_.FastForwardBy(base::Minutes(20));
  EXPECT_EQ(1, provider_ptr->has_independent_metrics_calls());
  EXPECT_FALSE(service.has_unsent_logs());

  // Re-enabling recording in the same session restarts independent metrics
  // polling.
  provider_ptr->set_has_metrics(false);
  service.Start();
  task_environment_.FastForwardBy(2 * initialization_delay);
  EXPECT_EQ(2, provider_ptr->has_independent_metrics_calls());
}

TEST_F(MetricsServiceTest,
       PrepareProviderMetricsDiscardsStaleInFlightLogAfterStopAndStart) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  auto provider = std::make_unique<DeferredIndependentMetricsProvider>();
  DeferredIndependentMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));

  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(2 * initialization_delay);
  ASSERT_EQ(1, provider_ptr->provide_independent_metrics_calls());
  ASSERT_TRUE(provider_ptr->HasPendingDoneCallback());

  // Stop and immediately re-enable recording (without Purge()) while the
  // independent metrics load is still in flight, verifying DisableRecording()
  // alone invalidates the in-flight load.
  service.Stop();
  service.Start();
  ASSERT_TRUE(service.recording_active());

  // Stop() persists the open ongoing log into the log store (since Purge() was
  // not called). Completing the stale pre-stop load must not add a new log
  // despite recording being active again, while still resetting
  // independent_loader_active_.
  MetricsLogStore* log_store = service.LogStoreForTest();
  const size_t ongoing_logs_after_restart = log_store->ongoing_log_count();
  provider_ptr->RunPendingDoneCallback(true);
  EXPECT_EQ(ongoing_logs_after_restart, log_store->ongoing_log_count());

  // The next scheduled check (5s after the first found log) should start a new
  // independent load that succeeds and is stored.
  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_EQ(2, provider_ptr->provide_independent_metrics_calls());
  ASSERT_TRUE(provider_ptr->HasPendingDoneCallback());
  provider_ptr->set_has_metrics(false);
  const size_t ongoing_logs_before_new_load = log_store->ongoing_log_count();
  provider_ptr->RunPendingDoneCallback(true);
  EXPECT_EQ(ongoing_logs_before_new_load + 1, log_store->ongoing_log_count());
}

TEST_F(MetricsServiceTest,
       PrepareProviderMetricsDiscardsStaleInFlightLogOnPurge) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  auto provider = std::make_unique<DeferredIndependentMetricsProvider>();
  DeferredIndependentMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));

  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(2 * initialization_delay);
  ASSERT_EQ(1, provider_ptr->provide_independent_metrics_calls());
  ASSERT_TRUE(provider_ptr->HasPendingDoneCallback());

  // Purge while recording remains active (e.g. OnClonedInstallDetected()),
  // verifying Purge() alone invalidates the in-flight load.
  service.Purge();
  ASSERT_TRUE(service.recording_active());

  provider_ptr->RunPendingDoneCallback(true);
  EXPECT_FALSE(service.has_unsent_logs());

  // Subsequent independent loads should still succeed once the stale load
  // finishes and clears independent_loader_active_.
  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_EQ(2, provider_ptr->provide_independent_metrics_calls());
  ASSERT_TRUE(provider_ptr->HasPendingDoneCallback());
  provider_ptr->set_has_metrics(false);
  provider_ptr->RunPendingDoneCallback(true);
  EXPECT_TRUE(service.has_unsent_logs());
}

TEST_F(MetricsServiceTest, StopAndDiscardLogsDiscardsCurrentLogWithoutSaving) {
  class CountingMetricsProvider : public TestMetricsProvider {
   public:
    void OnDidCreateMetricsLog() override { ++did_create_calls_; }
    void ProvideSystemProfileMetrics(
        SystemProfileProto* system_profile_proto) override {
      TestMetricsProvider::ProvideSystemProfileMetrics(system_profile_proto);
      ++system_profile_calls_;
    }

    int did_create_calls() const { return did_create_calls_; }
    int system_profile_calls() const { return system_profile_calls_; }

   private:
    int did_create_calls_ = 0;
    int system_profile_calls_ = 0;
  };

  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  auto provider = std::make_unique<CountingMetricsProvider>();
  CountingMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));

  service.InitializeMetricsRecordingState();
  service.Start();

  // Advance to SENDING_LOGS so normal Stop() would close and persist a log.
  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  ASSERT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  // Clear logs and saved system profile before calling StopAndDiscardLogs() so
  // we can verify StopAndDiscardLogs() neither creates a new log nor rewrites
  // the saved system profile.
  service.Purge();
  ASSERT_FALSE(service.has_unsent_logs());
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());

  const int did_create_before = provider_ptr->did_create_calls();
  const int system_profile_before = provider_ptr->system_profile_calls();

  service.StopAndDiscardLogs();

  EXPECT_FALSE(service.recording_active());
  EXPECT_TRUE(provider_ptr->on_recording_disabled_called());
  EXPECT_EQ(did_create_before, provider_ptr->did_create_calls());
  EXPECT_EQ(system_profile_before, provider_ptr->system_profile_calls());
  EXPECT_EQ(nullptr, service.GetCurrentLogForTest());
  EXPECT_FALSE(service.has_unsent_logs());
  EXPECT_TRUE(
      GetLocalState()->GetString(prefs::kStabilitySavedSystemProfile).empty());
  EXPECT_TRUE(GetLocalState()
                  ->GetString(prefs::kStabilitySavedSystemProfileHash)
                  .empty());
}

TEST_F(MetricsServiceTest, StopAndDiscardLogsFollowedByPurgeClearsAllState) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();

  // Advance to SENDING_LOGS so an unsent log and saved system profile exist.
  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  ASSERT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  ASSERT_TRUE(service.has_unsent_logs());
  ASSERT_FALSE(
      GetLocalState()->GetString(prefs::kStabilitySavedSystemProfile).empty());

  // Production opt-out order: StopAndDiscardLogs() followed by Purge().
  service.StopAndDiscardLogs();
  service.Purge();

  EXPECT_FALSE(service.recording_active());
  EXPECT_EQ(nullptr, service.GetCurrentLogForTest());
  EXPECT_FALSE(service.has_unsent_logs());
  EXPECT_TRUE(
      GetLocalState()->GetString(prefs::kStabilitySavedSystemProfile).empty());
  EXPECT_TRUE(GetLocalState()
                  ->GetString(prefs::kStabilitySavedSystemProfileHash)
                  .empty());
}

TEST_F(MetricsServiceTest, InFlightAsyncPeriodicLogDiscardedOnOptOut) {
  EnableMetricsReporting();
  CapturingMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  auto provider = std::make_unique<CountingDidCreateMetricsProvider>();
  CountingDidCreateMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));
  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  ASSERT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_TRUE(client.HasPendingCallback());

  // Trigger OnFinalLogInfoCollectionDone(), which posts the async log
  // finalization task to ThreadPool.
  client.RunPendingCallback();

  // Stop and purge before the ThreadPool reply runs on the main thread.
  service.Stop();
  service.Purge();
  const int did_create_before_reply = provider_ptr->did_create_calls();

  // Let the background finalization task and its main-thread reply run.
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(service.recording_active());
  EXPECT_FALSE(service.has_unsent_logs());
  EXPECT_FALSE(service.LogStoreForTest()->has_staged_log());
  EXPECT_EQ(did_create_before_reply, provider_ptr->did_create_calls());
}

TEST_F(MetricsServiceTest,
       InFlightAsyncPeriodicLogDiscardedAfterStopAndStart) {
  EnableMetricsReporting();
  CapturingMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  auto provider = std::make_unique<CountingDidCreateMetricsProvider>();
  CountingDidCreateMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));
  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_TRUE(client.HasPendingCallback());

  // Start async periodic log finalization on ThreadPool.
  client.RunPendingCallback();

  // Stop and immediately re-enable recording (without Purge()) before the
  // ThreadPool reply runs, verifying DisableRecording() alone invalidates the
  // in-flight log and EnableRecording() defers OnDidCreateMetricsLog() until
  // the stale background snapshot finishes.
  service.Stop();
  const int did_create_before_start = provider_ptr->did_create_calls();
  service.Start();
  EXPECT_EQ(did_create_before_start, provider_ptr->did_create_calls());
  const size_t log_count_before_reply =
      service.LogStoreForTest()->ongoing_log_count();

  // Let the stale pre-stop ThreadPool reply run; it must be discarded without
  // adding to the log store, while invoking the deferred
  // OnDidCreateMetricsLog() for the replacement log now that recording is
  // active.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(service.recording_active());
  EXPECT_EQ(log_count_before_reply,
            service.LogStoreForTest()->ongoing_log_count());
  EXPECT_EQ(did_create_before_start + 1, provider_ptr->did_create_calls());

  // Verify the rotation scheduler recovers after re-opt-in and produces a new
  // periodic log on the next interval.
  service.Purge();
  task_environment_.FastForwardBy(client.GetUploadInterval());
  ASSERT_TRUE(client.HasPendingCallback());
  client.RunPendingCallback();
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(service.has_unsent_logs());
}

TEST_F(MetricsServiceTest, InFlightAsyncPeriodicLogDiscardedOnPurge) {
  EnableMetricsReporting();
  CapturingMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  auto provider = std::make_unique<CountingDidCreateMetricsProvider>();
  CountingDidCreateMetricsProvider* provider_ptr = provider.get();
  service.RegisterMetricsProvider(std::move(provider));
  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_TRUE(client.HasPendingCallback());

  // Start async periodic log finalization on ThreadPool.
  client.RunPendingCallback();

  // Purge while recording remains active (e.g. OnClonedInstallDetected()),
  // verifying Purge() alone invalidates the in-flight log.
  service.Purge();
  ASSERT_TRUE(service.recording_active());
  const int did_create_before_reply = provider_ptr->did_create_calls();

  // Let the stale pre-purge ThreadPool reply run; it must be discarded without
  // storing, while still invoking OnDidCreateMetricsLog() for the replacement
  // log that was opened with call_providers=false.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(service.recording_active());
  EXPECT_FALSE(service.has_unsent_logs());
  EXPECT_FALSE(service.LogStoreForTest()->has_staged_log());
  EXPECT_EQ(did_create_before_reply + 1, provider_ptr->did_create_calls());

  // Verify the rotation scheduler recovers and produces a new periodic log on
  // the next interval.
  task_environment_.FastForwardBy(client.GetUploadInterval());
  ASSERT_TRUE(client.HasPendingCallback());
  client.RunPendingCallback();
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(service.has_unsent_logs());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(MetricsServiceTest, ResetClientIdReplacesOpenCurrentLog) {
  constexpr char kRecoveredClientId[] = "11111111-1111-4111-8111-111111111111";
  GetLocalState()->SetString(prefs::kMetricsClientID, kRecoveredClientId);
  GetLocalState()->SetInteger(prefs::kMetricsLogRecordId, 42);
  GetLocalState()->SetInteger(prefs::kMetricsLogFinalizedRecordId, 41);
  GetLocalState()->SetInteger(prefs::kMetricsSessionID, 10);
  GetLocalState()->SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset,
                              BirthYearOffsetState::kUnavailableValue);

  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();

  ASSERT_TRUE(service.recording_active());
  ASSERT_EQ(kRecoveredClientId, service.GetClientId());
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(MetricsLog::Hash(kRecoveredClientId),
            service.GetCurrentLogForTest()->uma_proto()->client_id());
  EXPECT_EQ(11, service.GetCurrentLogForTest()->uma_proto()->session_id());

  // Resetting the client ID while recording is active must discard the open log
  // bound to the old ID and open a fresh log stamped with the new ID and
  // reset session/record IDs.
  service.ResetClientId();

  const std::string new_client_id = service.GetClientId();
  EXPECT_FALSE(new_client_id.empty());
  EXPECT_NE(kRecoveredClientId, new_client_id);
  const int offset = GetLocalState()->GetInteger(
      prefs::kMetricsUserDemographicsBirthYearOffset);
  EXPECT_GE(offset, -BirthYearOffsetState::kRange);
  EXPECT_LE(offset, BirthYearOffsetState::kRange);
  ASSERT_NE(nullptr, service.GetCurrentLogForTest());
  EXPECT_EQ(MetricsLog::Hash(new_client_id),
            service.GetCurrentLogForTest()->uma_proto()->client_id());
  EXPECT_EQ(0, service.GetCurrentLogForTest()->uma_proto()->session_id());
  EXPECT_EQ(0, GetLocalState()->GetInteger(prefs::kMetricsSessionID));
  EXPECT_TRUE(GetLocalState()
                  ->FindPreference(prefs::kMetricsLogFinalizedRecordId)
                  ->IsDefaultValue());
}

TEST_F(MetricsServiceTest,
       OngoingLogNotFlushedBeforeInitialLogWhenUserLogStoreSet) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  MetricsLogStore* test_log_store = service.LogStoreForTest();
  std::unique_ptr<TestUnsentLogStore> alternate_ongoing_log_store =
      InitializeTestLogStoreAndGet();
  TestUnsentLogStore* alternate_ongoing_log_store_ptr =
      alternate_ongoing_log_store.get();

  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(0u, test_log_store->ongoing_log_count());

  service.SetUserLogStore(std::move(alternate_ongoing_log_store));

  // Initial logs should not have been collected so the ongoing log being
  // recorded should not be flushed when a user log store is mounted.
  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(0u, test_log_store->ongoing_log_count());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  // When the init task is complete, the first ongoing log should be created
  // in the alternate ongoing log store.
  EXPECT_EQ(0u, test_log_store->initial_log_count());
  EXPECT_EQ(0u, test_log_store->ongoing_log_count());
  EXPECT_EQ(1u, alternate_ongoing_log_store_ptr->size());
}

TEST_F(MetricsServiceTest,
       OngoingLogFlushedAfterInitialLogWhenUserLogStoreSet) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  MetricsLogStore* test_log_store = service.LogStoreForTest();
  std::unique_ptr<TestUnsentLogStore> alternate_ongoing_log_store =
      InitializeTestLogStoreAndGet();

  // Init state.
  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(0u, test_log_store->ongoing_log_count());

  // Fast forward the time by |initialization_delay|, which is when the pending
  // init tasks will run.
  base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  EXPECT_EQ(TestMetricsService::INIT_TASK_DONE, service.state());

  // Fast forward the time until the MetricsRotationScheduler first runs, which
  // should complete the first ongoing log.
  // Note: The first log is only created after N = GetInitialIntervalSeconds()
  // seconds since the start, and since we already fast forwarded by
  // |initialization_delay| once, we only need to fast forward by
  // N - |initialization_delay|.
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(1u, test_log_store->ongoing_log_count());

  // User log store set post-init.
  service.SetUserLogStore(std::move(alternate_ongoing_log_store));

  // Another log should have been flushed from setting the user log store.
  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(2u, test_log_store->ongoing_log_count());
}

TEST_F(MetricsServiceTest, OngoingLogDiscardedAfterEarlyUnsetUserLogStore) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will create the first ongoing log.
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  MetricsLogStore* test_log_store = service.LogStoreForTest();
  std::unique_ptr<TestUnsentLogStore> alternate_ongoing_log_store =
      InitializeTestLogStoreAndGet();

  ASSERT_EQ(0u, test_log_store->initial_log_count());
  ASSERT_EQ(0u, test_log_store->ongoing_log_count());

  service.SetUserLogStore(std::move(alternate_ongoing_log_store));

  // Unset the user log store before we started sending logs.
  base::UmaHistogramBoolean("Test.Before.Histogram", true);
  service.UnsetUserLogStore();
  base::UmaHistogramBoolean("Test.After.Histogram", true);

  // Verify that the current log was discarded.
  EXPECT_FALSE(service.GetCurrentLogForTest());

  // Verify that histograms from before unsetting the user log store were
  // flushed.
  EXPECT_EQ(0, GetHistogramDeltaTotalCount("Test.Before.Histogram"));
  EXPECT_EQ(1, GetHistogramDeltaTotalCount("Test.After.Histogram"));

  // Clean up histograms.
  base::StatisticsRecorder::ForgetHistogramForTesting("Test.Before.Histogram");
  base::StatisticsRecorder::ForgetHistogramForTesting("Test.After.Histogram");
}

TEST_F(MetricsServiceTest, UnsettingLogStoreShouldDisableRecording) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());

  service.InitializeMetricsRecordingState();
  // Start() will register the service to start recording.
  service.Start();
  ASSERT_TRUE(service.recording_active());

  // Register, set and unset a log store.
  // This will clear the log file and thus should also stop recording.
  std::unique_ptr<TestUnsentLogStore> alternate_ongoing_log_store =
      InitializeTestLogStoreAndGet();
  service.SetUserLogStore(std::move(alternate_ongoing_log_store));
  service.UnsetUserLogStore();
  ASSERT_FALSE(service.recording_active());

  // This should not crash.
  base::RecordAction(base::UserMetricsAction("TestAction"));
}

TEST_F(MetricsServiceTest,
       StopAndDiscardLogsFollowedByUnsetUserLogStoreBeforeSendingLogs) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();
  ASSERT_EQ(TestMetricsService::INIT_TASK_SCHEDULED, service.state());

  service.SetUserLogStore(InitializeTestLogStoreAndGet());
  service.StopAndDiscardLogs();
  ASSERT_EQ(nullptr, service.GetCurrentLogForTest());

  // Unsetting the user log store after StopAndDiscardLogs() before SENDING_LOGS
  // must not crash on a null current_log_.
  service.UnsetUserLogStore();
  EXPECT_FALSE(service.HasUserLogStore());
  EXPECT_FALSE(service.recording_active());
  EXPECT_EQ(nullptr, service.GetCurrentLogForTest());
}

TEST_F(MetricsServiceTest,
       StopAndDiscardLogsFollowedByUnsetUserLogStoreAfterSendingLogs) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  service.SetUserLogStore(InitializeTestLogStoreAndGet());
  service.StopAndDiscardLogs();
  service.Purge();
  ASSERT_EQ(nullptr, service.GetCurrentLogForTest());

  // Unsetting the user log store after StopAndDiscardLogs() once SENDING_LOGS
  // is reached must not reopen current_log_ while recording is inactive.
  service.UnsetUserLogStore();
  EXPECT_FALSE(service.HasUserLogStore());
  EXPECT_FALSE(service.recording_active());
  EXPECT_EQ(nullptr, service.GetCurrentLogForTest());
  EXPECT_FALSE(service.has_unsent_logs());
}

TEST_F(MetricsServiceTest,
       StopAndDiscardLogsFollowedBySetUserLogStoreAfterSendingLogs) {
  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();
  service.Start();

  const base::TimeDelta initialization_delay = service.GetInitializationDelay();
  task_environment_.FastForwardBy(initialization_delay);
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()) -
      initialization_delay);
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());

  // Simulate a device-level opt-out past SENDING_LOGS that also clears the
  // in-memory client ID.
  GetLocalState()->ClearPref(prefs::kMetricsClientID);
  service.StopAndDiscardLogs();
  service.Purge();
  GetMetricsStateManager()->ClearClientIdIfPrefCleared();
  ASSERT_TRUE(service.GetClientId().empty());
  ASSERT_EQ(nullptr, service.GetCurrentLogForTest());

  // Setting a user log store while recording is inactive must not reopen
  // current_log_ (which would also trip empty client ID DCHECKs).
  service.SetUserLogStore(InitializeTestLogStoreAndGet());
  EXPECT_TRUE(service.HasUserLogStore());
  EXPECT_FALSE(service.recording_active());
  EXPECT_EQ(nullptr, service.GetCurrentLogForTest());
  EXPECT_FALSE(service.has_unsent_logs());
}

#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(MetricsServiceTest, FlushPersistentSystemProfileSkippedOnShutdown) {
  class TestFlushTrackingAllocator
      : public base::LocalPersistentMemoryAllocator {
   public:
    TestFlushTrackingAllocator()
        : base::LocalPersistentMemoryAllocator(64 << 10, 0, "") {}

    // PersistentMemoryAllocator:
    void FlushPartialRange(size_t offset, size_t length, bool sync) override {
      if (sync) {
        base::AutoLock lock(lock_);
        flushed_offsets_.push_back(offset);
      }
    }

    size_t sync_flush_count() const {
      base::AutoLock lock(lock_);
      return flushed_offsets_.size();
    }

    std::vector<size_t> flushed_offsets() const {
      base::AutoLock lock(lock_);
      return flushed_offsets_;
    }

   private:
    mutable base::Lock lock_;
    std::vector<size_t> flushed_offsets_ GUARDED_BY(lock_);
  };

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kFlushPersistentSystemProfileOnWrite);

  base::GlobalHistogramAllocator* old_allocator =
      base::GlobalHistogramAllocator::ReleaseForTesting();
  auto tracking_allocator = std::make_unique<TestFlushTrackingAllocator>();
  TestFlushTrackingAllocator* raw_allocator = tracking_allocator.get();
  base::GlobalHistogramAllocator::CreateWithAllocatorForTesting(
      std::move(tracking_allocator));
  GlobalPersistentSystemProfile::GetInstance()->RegisterPersistentAllocator(
      raw_allocator);

  EnableMetricsReporting();
  TestMetricsServiceClient client;
  TestMetricsService service(GetMetricsStateManager(), &client,
                             GetLocalState());
  service.InitializeMetricsRecordingState();

  std::unique_ptr<MetricsLog> log =
      service.CreateLogForTesting(MetricsLog::ONGOING_LOG);

  // Explicit flush_persistent_system_profile=true schedules a sync FlushBlock()
  // for the active persistent system profile segment(s).
  const std::vector<base::PersistentMemoryAllocator::Reference> expected_refs =
      GlobalPersistentSystemProfile::GetInstance()->GetFlushRefs(raw_allocator);
  ASSERT_EQ(1U, expected_refs.size());
  service.RecordCurrentEnvironment(log.get(), /*complete=*/true,
                                   /*flush_persistent_system_profile=*/true);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1U, raw_allocator->sync_flush_count());
  EXPECT_EQ(std::vector<size_t>({expected_refs[0]}),
            raw_allocator->flushed_offsets());

  // Explicit flush_persistent_system_profile=false skips the flush.
  service.RecordCurrentEnvironment(log.get(), /*complete=*/true,
                                   /*flush_persistent_system_profile=*/false);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1U, raw_allocator->sync_flush_count());

  // Starting recording triggers a flush in EnableRecording(); advance mock time
  // to SENDING_LOGS so Stop() exercises CloseCurrentLog(kServiceShutdown), then
  // verify Stop() stores the ongoing log without scheduling a flush.
  service.Start();
  task_environment_.FastForwardBy(service.GetInitializationDelay());
  task_environment_.FastForwardBy(
      base::Seconds(MetricsScheduler::GetInitialIntervalSeconds()));
  task_environment_.RunUntilIdle();
  ASSERT_EQ(TestMetricsService::SENDING_LOGS, service.state());
  const size_t flushes_before_stop = raw_allocator->sync_flush_count();
  EXPECT_GT(flushes_before_stop, 1U);
  const size_t logs_before_stop =
      service.LogStoreForTest()->ongoing_log_count();

  service.Stop();
  task_environment_.RunUntilIdle();
  EXPECT_GT(service.LogStoreForTest()->ongoing_log_count(), logs_before_stop);
  EXPECT_EQ(flushes_before_stop, raw_allocator->sync_flush_count());

  GlobalPersistentSystemProfile::GetInstance()->DeregisterPersistentAllocator(
      raw_allocator);
  raw_allocator = nullptr;
  base::GlobalHistogramAllocator::ReleaseForTesting();
  base::GlobalHistogramAllocator::Set(old_allocator);
}

}  // namespace metrics
