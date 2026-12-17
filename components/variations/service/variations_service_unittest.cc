// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/service/variations_service.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/byte_size.h"
#include "base/feature_list.h"
#include "base/features.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "base/types/pass_key.h"
#include "base/values.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/metrics/clean_exit_beacon.h"
#include "components/metrics/client_info.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/network_time/network_time_tracker.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/client_filterable_state.h"
#include "components/variations/hashing.h"
#include "components/variations/metrics.h"
#include "components/variations/platform_field_trials.h"
#include "components/variations/pref_names.h"
#include "components/variations/proto/study.pb.h"
#include "components/variations/proto/variations_seed.pb.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/study_filtering.h"
#include "components/variations/variations_associated_data.h"
#include "components/variations/variations_crash_keys.h"
#include "components/variations/variations_features.h"
#include "components/variations/variations_layers.h"
#include "components/variations/variations_seed_processor.h"
#include "components/variations/variations_seed_simulator.h"
#include "components/variations/variations_switches.h"
#include "components/version_info/channel.h"
#include "components/web_resource/resource_request_allowed_notifier_test_util.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

// A fake version of RuntimeMutableFeaturesHandlerBase, to generate PassKeys for
// testing purposes.  The real RuntimeMutableFeaturesHandlerBase class is not
// defined in `components/`. We're creating a surrogate of it here so that we
// can generate PassKeys for testing, without violating dependency layering.
namespace metrics {
class RuntimeMutableFeaturesHandlerBase {
 public:
  using PassKey = base::PassKey<RuntimeMutableFeaturesHandlerBase>;
  static PassKey CreatePassKeyForTesting() { return PassKey(); }
};
}  // namespace metrics

namespace variations {
namespace {

// The below seed and signature pair were generated using the server's
// private key.
const char kBase64SeedData[] =
    "CigxZDI5NDY0ZmIzZDc4ZmYxNTU2ZTViNTUxYzY0NDdjYmM3NGU1ZmQwEr0BCh9VTUEtVW5p"
    "Zm9ybWl0eS1UcmlhbC0xMC1QZXJjZW50GICckqUFOAFCB2RlZmF1bHRKCwoHZGVmYXVsdBAB"
    "SgwKCGdyb3VwXzAxEAFKDAoIZ3JvdXBfMDIQAUoMCghncm91cF8wMxABSgwKCGdyb3VwXzA0"
    "EAFKDAoIZ3JvdXBfMDUQAUoMCghncm91cF8wNhABSgwKCGdyb3VwXzA3EAFKDAoIZ3JvdXBf"
    "MDgQAUoMCghncm91cF8wORAB";
const char kBase64SeedSignature[] =
    "MEQCIDD1IVxjzWYncun+9IGzqYjZvqxxujQEayJULTlbTGA/AiAr0oVmEgVUQZBYq5VLOSvy"
    "96JkMYgzTkHPwbv7K/CmgA==";

const char kPrepareRuntimeMutableChangesResultMetric[] =
    "Variations.PrepareRuntimeMutableChanges.Result";
const char kApplyRuntimeMutableChangesHasConflictingChangesMetric[] =
    "Variations.ApplyRuntimeMutableChanges.HasConflictingChanges";
const char kApplyRuntimeMutableChangesValidationFailedStudyNameMetric[] =
    "Variations.ApplyRuntimeMutableChanges.ValidationFailedStudyName";
const char kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric[] =
    "Variations.SimulateAndApplyRuntimeMutableChanges.RotateUmaLogResult";
const char kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric[] =
    "Variations.SimulateAndApplyRuntimeMutableChanges.RotateUmaLogTime";
const char kSimulateAndApplyRuntimeMutableChangesTimeMetric[] =
    "Variations.SimulateAndApplyRuntimeMutableChanges.Time";

// TODO(crbug.com/40742801): Remove when fake VariationsServiceClient created.
class TestVariationsServiceClient : public VariationsServiceClient {
 public:
  TestVariationsServiceClient() {
    test_shared_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
  }

  TestVariationsServiceClient(const TestVariationsServiceClient&) = delete;
  TestVariationsServiceClient& operator=(const TestVariationsServiceClient&) =
      delete;

  ~TestVariationsServiceClient() override = default;

  // VariationsServiceClient:
  base::Version GetVersionForSimulation() override {
    return version_for_simulation_;
  }
  void set_version_for_simulation(const base::Version& version) {
    version_for_simulation_ = version;
  }
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory()
      override {
    return test_shared_loader_factory_;
  }
  network_time::NetworkTimeTracker* GetNetworkTimeTracker() override {
    return network_time_tracker_;
  }

  void set_network_time_tracker(
      network_time::NetworkTimeTracker* network_time_tracker) {
    network_time_tracker_ = network_time_tracker;
  }
  bool OverridesRestrictParameter(std::string* parameter) override {
    if (restrict_parameter_.empty()) {
      return false;
    }
    *parameter = restrict_parameter_;
    return true;
  }
  bool IsEnterprise() override {
    if (ui_task_runner_) {
      EXPECT_TRUE(ui_task_runner_->RunsTasksInCurrentSequence());
    }
    ++is_enterprise_call_count_;
    return false;
  }
  bool IsChromeEnterpriseCoreSupported() override {
    if (ui_task_runner_) {
      EXPECT_TRUE(ui_task_runner_->RunsTasksInCurrentSequence());
    }
    ++enterprise_groups_call_count_;
    return false;
  }
  void set_ui_task_runner(
      scoped_refptr<base::SequencedTaskRunner> ui_task_runner) {
    ui_task_runner_ = std::move(ui_task_runner);
  }
  int is_enterprise_call_count() const { return is_enterprise_call_count_; }
  int enterprise_groups_call_count() const {
    return enterprise_groups_call_count_;
  }

  void set_restrict_parameter(const std::string& value) {
    restrict_parameter_ = value;
  }

  void set_channel(version_info::Channel channel) { channel_ = channel; }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  metrics::MetricsService::RotateUmaLogResult RotateUmaLogForRuntimeMutability(
      metrics::MetricsService::RuntimeMutabilityPassKey) override {
    rotate_uma_log_for_runtime_mutability_call_count_++;
    return rotate_uma_log_result_;
  }

  void set_rotate_uma_log_result(
      metrics::MetricsService::RotateUmaLogResult result) {
    rotate_uma_log_result_ = result;
  }

  int rotate_uma_log_for_runtime_mutability_call_count() const {
    return rotate_uma_log_for_runtime_mutability_call_count_;
  }

  bool ShouldDelayRuntimeMutability(
      metrics::MetricsService::RuntimeMutabilityPassKey) override {
    return should_delay_runtime_mutability_;
  }

  void set_should_delay_runtime_mutability(
      bool should_delay_runtime_mutability) {
    should_delay_runtime_mutability_ = should_delay_runtime_mutability;
  }

  bool HasPendingNativeVariationsSeed() override {
    return has_pending_native_variations_seed_;
  }

  void set_has_pending_native_variations_seed(
      bool has_pending_native_variations_seed) {
    has_pending_native_variations_seed_ = has_pending_native_variations_seed;
  }

  std::unique_ptr<SeedResponse> TakeSeedFromNativeVariationsSeedStore()
      override {
    take_seed_from_native_call_count_++;
    return std::move(native_seed_);
  }

  void set_native_seed(std::unique_ptr<SeedResponse> native_seed) {
    native_seed_ = std::move(native_seed);
  }

  int take_seed_from_native_call_count() const {
    return take_seed_from_native_call_count_;
  }

  void ClearNativeVariationsSeed() override { clear_native_seed_call_count_++; }

  int clear_native_seed_call_count() const {
    return clear_native_seed_call_count_;
  }

 private:
  // VariationsServiceClient:
  version_info::Channel GetChannel() override { return channel_; }

  std::string restrict_parameter_;
  version_info::Channel channel_ = version_info::Channel::UNKNOWN;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
  int rotate_uma_log_for_runtime_mutability_call_count_ = 0;
  int take_seed_from_native_call_count_ = 0;
  int clear_native_seed_call_count_ = 0;
  std::unique_ptr<SeedResponse> native_seed_;
  bool has_pending_native_variations_seed_ = false;
  metrics::MetricsService::RotateUmaLogResult rotate_uma_log_result_ =
      metrics::MetricsService::RotateUmaLogResult::kSuccess;
  bool should_delay_runtime_mutability_ = false;
  base::Version version_for_simulation_;
  scoped_refptr<base::SequencedTaskRunner> ui_task_runner_;
  int is_enterprise_call_count_ = 0;
  int enterprise_groups_call_count_ = 0;
  raw_ptr<network_time::NetworkTimeTracker> network_time_tracker_ = nullptr;
};

// A test class used to validate expected functionality in VariationsService.
class TestVariationsService : public VariationsService {
 public:
  TestVariationsService(
      std::unique_ptr<web_resource::TestRequestAllowedNotifier> test_notifier,
      PrefService* local_state,
      metrics::MetricsStateManager* state_manager,
      bool use_secure_url,
      std::unique_ptr<TestVariationsServiceClient> client =
          std::make_unique<TestVariationsServiceClient>())
      : VariationsService(std::move(client),
                          std::move(test_notifier),
                          local_state,
                          state_manager) {
    interception_url_ =
        GetVariationsServerURL(use_secure_url ? USE_HTTPS : USE_HTTP);
    set_variations_server_url(interception_url_);
  }

  TestVariationsService(const TestVariationsService&) = delete;
  TestVariationsService& operator=(const TestVariationsService&) = delete;

  ~TestVariationsService() override = default;

  GURL interception_url() { return interception_url_; }
  void set_intercepts_fetch(bool value) { intercepts_fetch_ = value; }
  void set_insecure_url(const GURL& url) {
    set_insecure_variations_server_url(url);
  }
  void set_last_request_was_retry(bool was_retry) {
    set_last_request_was_http_retry(was_retry);
  }
  void set_latest_serial_number(const std::string& serial_number) {
    latest_serial_number_ = serial_number;
  }
  void set_seed_stores_succeed(bool value) { seed_stores_succeed_ = value; }
  bool fetch_attempted() const { return fetch_attempted_; }
  bool seed_stored() const { return seed_stored_; }
  const std::string& stored_country() const { return stored_country_; }
  const std::string& stored_geo_level() const { return stored_geo_level_; }
  bool delta_compressed_seed() const { return delta_compressed_seed_; }
  bool gzip_compressed_seed() const { return gzip_compressed_seed_; }
  bool runtime_simulation_called() const { return runtime_simulation_called_; }
  base::Time stored_date() const { return stored_date_; }

  bool CallMaybeRetryOverHTTP() { return CallMaybeRetryOverHTTPForTesting(); }
  using VariationsService::OnSeedStoreResult;
  void SimulateAndApplyRuntimeMutableChanges(VariationsSeed seed) override {
    runtime_simulation_called_ = true;
    VariationsService::SimulateAndApplyRuntimeMutableChanges(std::move(seed));
  }

  const std::string& GetLatestSerialNumber() override {
    return latest_serial_number_;
  }

  void DoActualFetch() override {
    if (intercepts_fetch_) {
      fetch_attempted_ = true;
      return;
    }

    VariationsService::DoActualFetch();
    base::RunLoop().RunUntilIdle();
  }

  void DoFetchFromURL(const GURL& url,
                      std::string header_serial_number) override {
    last_header_serial_number_ = header_serial_number;
    if (intercepts_fetch_) {
      fetch_attempted_ = true;
      if (fetch_intercepted_callback_) {
        std::move(fetch_intercepted_callback_).Run();
      }
      return;
    }

    VariationsService::DoFetchFromURL(url, std::move(header_serial_number));
  }

  const std::string& last_header_serial_number() const {
    return last_header_serial_number_;
  }

  void set_fetch_intercepted_callback(base::OnceClosure callback) {
    fetch_intercepted_callback_ = std::move(callback);
  }

  // Forward StoreSeed() calls to VariationsService::StoreSeed().
  void set_use_real_store_seed(bool use_real) {
    use_real_store_seed_ = use_real;
  }

  void StoreSeed(std::string seed_data,
                 std::string seed_signature,
                 std::string country_code,
                 std::string geo_level1,
                 base::Time seed_date,
                 bool is_delta_compressed,
                 bool is_gzip_compressed) override {
    seed_stored_ = true;
    stored_seed_data_ = seed_data;
    stored_country_ = country_code;
    stored_geo_level_ = geo_level1;
    stored_date_ = seed_date;
    delta_compressed_seed_ = is_delta_compressed;
    gzip_compressed_seed_ = is_gzip_compressed;
    if (use_real_store_seed_) {
      CHECK(seed_stores_succeed_);
      VariationsService::StoreSeed(
          std::move(seed_data), std::move(seed_signature),
          std::move(country_code), std::move(geo_level1), seed_date,
          is_delta_compressed, is_gzip_compressed);
    } else {
      OnSeedStoreResult(is_delta_compressed, seed_stores_succeed_,
                        VariationsSeed());
    }
  }

  TestVariationsServiceClient* client() {
    return static_cast<TestVariationsServiceClient*>(
        VariationsService::client());
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return client()->test_url_loader_factory();
  }

 private:
  GURL interception_url_;
  bool intercepts_fetch_ = true;
  bool fetch_attempted_ = false;
  std::string latest_serial_number_;
  bool seed_stores_succeed_ = true;
  bool seed_stored_ = false;
  std::string stored_seed_data_;
  std::string stored_country_;
  std::string stored_geo_level_;
  bool delta_compressed_seed_ = false;
  bool gzip_compressed_seed_ = false;
  bool runtime_simulation_called_ = false;
  base::OnceClosure fetch_intercepted_callback_;
  std::string last_header_serial_number_;
  base::Time stored_date_;
  bool use_real_store_seed_ = false;
};

class TestVariationsServiceObserver : public VariationsService::Observer {
 public:
  TestVariationsServiceObserver() = default;

  TestVariationsServiceObserver(const TestVariationsServiceObserver&) = delete;
  TestVariationsServiceObserver& operator=(
      const TestVariationsServiceObserver&) = delete;

  ~TestVariationsServiceObserver() override = default;

  void OnExperimentChangesDetected(Severity severity) override {
    switch (severity) {
      case BEST_EFFORT:
        ++best_effort_changes_notified_;
        break;
      case CRITICAL:
        ++crticial_changes_notified_;
        break;
    }
  }

  void OnSeedFetched() override { ++seed_fetched_notified_; }

  void OnCountryOrAdminAreaChanged() override {
    ++country_or_admin_area_changed_notified_;
    if (on_country_or_admin_area_changed_callback_) {
      on_country_or_admin_area_changed_callback_.Run();
    }
  }

  void set_on_country_or_admin_area_changed_callback(
      base::RepeatingClosure callback) {
    on_country_or_admin_area_changed_callback_ = std::move(callback);
  }

  int best_effort_changes_notified() const {
    return best_effort_changes_notified_;
  }

  int crticial_changes_notified() const { return crticial_changes_notified_; }

  int seed_fetched_notified() const { return seed_fetched_notified_; }

  int country_or_admin_area_changed_notified() const {
    return country_or_admin_area_changed_notified_;
  }

 private:
  // Number of notification received with BEST_EFFORT severity.
  int best_effort_changes_notified_ = 0;

  // Number of notification received with CRITICAL severity.
  int crticial_changes_notified_ = 0;

  // Number of notifications received for seed fetch completion.
  int seed_fetched_notified_ = 0;

  // Number of notifications received for country / admin area / day changes.
  int country_or_admin_area_changed_notified_ = 0;

  base::RepeatingClosure on_country_or_admin_area_changed_callback_;
};

// Constants used to create the test seed.
const char kTestSeedStudyName[] = "test";
const char kTestSeedExperimentName[] = "abc";
const int kTestSeedExperimentProbability = 100;
const char kTestSeedSerialNumber[] = "123";

// Populates |seed| with simple test data. The resulting seed will contain one
// study called "test", which contains one experiment called "abc" with
// probability weight 100. |seed|'s study field will be cleared before adding
// the new study.
VariationsSeed CreateTestSeed() {
  VariationsSeed seed;
  Study* study = seed.add_study();
  study->set_name(kTestSeedStudyName);
  study->set_default_experiment_name(kTestSeedExperimentName);
  Study_Experiment* experiment = study->add_experiment();
  experiment->set_name(kTestSeedExperimentName);
  experiment->set_probability_weight(kTestSeedExperimentProbability);
  seed.set_serial_number(kTestSeedSerialNumber);
  return seed;
}

// Serializes |seed| to protobuf binary format.
std::string SerializeSeed(const VariationsSeed& seed) {
  std::string serialized_seed;
  seed.SerializeToString(&serialized_seed);
  return serialized_seed;
}

// Adds an OK response to the test_url_loader_factory with IM headers.
void AddOKResponseWithIM(
    const GURL& interception_url,
    const std::string& body,
    const std::string& im,
    network::TestURLLoaderFactory* test_url_loader_factory) {
  std::string headers("HTTP/1.1 200 OK\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  if (!im.empty()) {
    head->headers->SetHeader("IM", im);
  }
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(body.size());
  test_url_loader_factory->AddResponse(interception_url, std::move(head), body,
                                       status);
}

}  // namespace

BASE_FEATURE(kTestRegularFeature, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_RUNTIME_MUTABLE_FEATURE(kTestRuntimeFeatureA,
                             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kTestRuntimeFeatureAParam,
                   &kTestRuntimeFeatureA,
                   "default_value");

enum class TestRuntimeEnum {
  kValue0 = 0,
  kValue1 = 1,
  kValue2 = 2,
  kMaxValue = kValue2,
};
constexpr base::FeatureParam<TestRuntimeEnum>::Option
    kTestRuntimeEnumOptions[] = {
        {TestRuntimeEnum::kValue0, "value_0"},
        {TestRuntimeEnum::kValue1, "value_1"},
        {TestRuntimeEnum::kValue2, "value_2"},
};
BASE_FEATURE_ENUM_PARAM(TestRuntimeEnum,
                        kTestRuntimeFeatureAEnumParam,
                        &kTestRuntimeFeatureA,
                        TestRuntimeEnum::kValue0,
                        &kTestRuntimeEnumOptions);

BASE_RUNTIME_MUTABLE_FEATURE(kTestRuntimeFeatureB,
                             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_RUNTIME_MUTABLE_FEATURE(kTestRuntimeFeatureC,
                             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_RUNTIME_MUTABLE_FEATURE(kTestRuntimeFeatureD,
                             base::FEATURE_DISABLED_BY_DEFAULT);

class VariationsServiceTest : public ::testing::Test {
 public:
  VariationsServiceTest(const VariationsServiceTest&) = delete;
  VariationsServiceTest& operator=(const VariationsServiceTest&) = delete;

 protected:
  VariationsServiceTest()
      : network_tracker_(network::TestNetworkConnectionTracker::GetInstance()),
        enabled_state_provider_(
            new metrics::TestEnabledStateProvider(false, false)) {
    network_time::NetworkTimeTracker::RegisterPrefs(prefs_.registry());
    metrics::MetricsStateManager::RegisterPrefs(prefs_.registry());
    VariationsService::RegisterPrefs(prefs_.registry());
    network_time_tracker_ = std::make_unique<network_time::NetworkTimeTracker>(
        std::make_unique<base::DefaultClock>(),
        std::make_unique<base::DefaultTickClock>(), &prefs_, nullptr,
        network_time::NetworkTimeTracker::FETCHES_ON_DEMAND_ONLY);
  }

  void TearDown() override {
    base::FeatureList::ClearFeatureCachedValueForTesting(kTestRuntimeFeatureA);
    base::FeatureList::ClearFeatureCachedValueForTesting(kTestRuntimeFeatureB);
    base::FeatureList::ClearFeatureCachedValueForTesting(kTestRuntimeFeatureC);
    base::FeatureList::ClearFeatureCachedValueForTesting(kTestRuntimeFeatureD);
    base::RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();
  }

  metrics::MetricsStateManager* GetMetricsStateManager(
      metrics::StartupVisibility startup_visibility =
          metrics::StartupVisibility::kUnknown) {
    // Lazy-initialize the metrics_state_manager so that it correctly reads the
    // stability state from prefs after tests have a chance to initialize it.
    if (!metrics_state_manager_) {
      metrics_state_manager_ = metrics::MetricsStateManager::Create(
          &prefs_, enabled_state_provider_.get(), std::wstring(),
          base::FilePath(), startup_visibility);
      metrics_state_manager_->InstantiateFieldTrialList();
    }
    return metrics_state_manager_.get();
  }

  network_time::NetworkTimeTracker* network_time_tracker() {
    return network_time_tracker_.get();
  }

 protected:
  // Declare task_environment_ first so task_environment_ is destroyed last,
  // after other members.
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple prefs_;
  raw_ptr<network::TestNetworkConnectionTracker> network_tracker_;

 private:
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  std::unique_ptr<metrics::TestEnabledStateProvider> enabled_state_provider_;
  std::unique_ptr<network_time::NetworkTimeTracker> network_time_tracker_;
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
};

TEST_F(VariationsServiceTest, GetVariationsServerURL) {
  const std::string default_variations_url =
      VariationsService::GetDefaultVariationsServerURLForTesting();

  std::string value;
  std::unique_ptr<TestVariationsServiceClient> client =
      std::make_unique<TestVariationsServiceClient>();
  TestVariationsServiceClient* raw_client = client.get();
  VariationsService service(
      std::move(client),
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager());
  GURL url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(base::StartsWith(url.spec(), default_variations_url,
                               base::CompareCase::SENSITIVE));
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, "restrict", &value));
  // There should be a fallback URL since restrict mode is not set.
  EXPECT_NE(GURL(),
            service.GetVariationsServerURL(TestVariationsService::USE_HTTP));

  prefs_.SetString(prefs::kVariationsRestrictParameter, "restricted");
  url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(base::StartsWith(url.spec(), default_variations_url,
                               base::CompareCase::SENSITIVE));
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "restrict", &value));
  EXPECT_EQ("restricted", value);
  // No fallback URL because restrict mode is set.
  EXPECT_EQ(GURL(),
            service.GetVariationsServerURL(TestVariationsService::USE_HTTP));

  // A client override should take precedence over what's in prefs_.
  raw_client->set_restrict_parameter("client");
  url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(base::StartsWith(url.spec(), default_variations_url,
                               base::CompareCase::SENSITIVE));
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "restrict", &value));
  EXPECT_EQ("client", value);
  // No fallback URL because restrict mode is set.
  EXPECT_EQ(GURL(),
            service.GetVariationsServerURL(TestVariationsService::USE_HTTP));

  // The value set via SetRestrictMode() should take precedence over what's
  // in prefs_ and a client override.
  service.SetRestrictMode("override");
  url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(base::StartsWith(url.spec(), default_variations_url,
                               base::CompareCase::SENSITIVE));
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "restrict", &value));
  EXPECT_EQ("override", value);
  // No fallback URL because restrict mode is set.
  EXPECT_EQ(GURL(),
            service.GetVariationsServerURL(TestVariationsService::USE_HTTP));
}

TEST_F(VariationsServiceTest, VariationsURLHasParams) {
  std::unique_ptr<TestVariationsServiceClient> client =
      std::make_unique<TestVariationsServiceClient>();
  TestVariationsServiceClient* raw_client = client.get();
  VariationsService service(
      std::move(client),
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager());
  raw_client->set_channel(version_info::Channel::UNKNOWN);
  GURL url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);

  // Corpus param should not be present by default.
  std::string corpus;
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, "corpus", &corpus));

  std::string osname;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "osname", &osname));
  EXPECT_FALSE(osname.empty());

  std::string milestone;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "milestone", &milestone));
  EXPECT_FALSE(milestone.empty());

  // Channel param should not be present for UNKNOWN channel.
  std::string channel;
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, "channel", &channel));
  EXPECT_TRUE(channel.empty());

  raw_client->set_channel(version_info::Channel::STABLE);
  url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "channel", &channel));
  EXPECT_FALSE(channel.empty());

  // Corpus param should be present if set via command line.
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      variations::switches::kVariationsSeedCorpus, "test_corpus");
  url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "corpus", &corpus));
  EXPECT_EQ(corpus, "test_corpus");
}

TEST_F(VariationsServiceTest, RespectsFakePlatformSwitch) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kFakeVariationsPlatform, "ios");
  GURL url = service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);

  std::string osname;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "osname", &osname));
  EXPECT_EQ(osname, "ios");
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(VariationsServiceTest, VariationsURLOsNameRespectsAndroidDeviceInfo) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);

  base::android::device_info::set_is_desktop_for_testing(true);
  GURL desktop_url =
      service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  std::string osname;
  EXPECT_TRUE(net::GetValueForKeyInQuery(desktop_url, "osname", &osname));
  EXPECT_EQ(osname, "android_desktop");

  base::android::device_info::set_is_desktop_for_testing(false);
  GURL mobile_url =
      service.GetVariationsServerURL(TestVariationsService::USE_HTTPS);
  EXPECT_TRUE(net::GetValueForKeyInQuery(mobile_url, "osname", &osname));
  EXPECT_EQ(osname, "android");

  base::android::device_info::reset_is_desktop_for_testing();
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(VariationsServiceTest, RequestsInitiallyNotAllowed) {
  std::unique_ptr<net::test::MockNetworkChangeNotifier>
      network_change_notifier = net::test::MockNetworkChangeNotifier::Create();
  // Pass ownership to TestVariationsService, but keep a weak pointer to
  // manipulate it for this test.
  std::unique_ptr<web_resource::TestRequestAllowedNotifier> test_notifier =
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_);
  web_resource::TestRequestAllowedNotifier* raw_notifier = test_notifier.get();
  TestVariationsService test_service(std::move(test_notifier), &prefs_,
                                     GetMetricsStateManager(), true);
  test_service.InitResourceRequestedAllowedNotifier();

  // Force the notifier to initially disallow requests.
  raw_notifier->SetRequestsAllowedOverride(false);
  test_service.StartRepeatedVariationsSeedFetch();
  EXPECT_FALSE(test_service.fetch_attempted());

  raw_notifier->NotifyObserver();
  EXPECT_TRUE(test_service.fetch_attempted());
}

TEST_F(VariationsServiceTest, RequestsInitiallyAllowed) {
  // Pass ownership to TestVariationsService, but keep a weak pointer to
  // manipulate it for this test.
  std::unique_ptr<web_resource::TestRequestAllowedNotifier> test_notifier =
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_);
  web_resource::TestRequestAllowedNotifier* raw_notifier = test_notifier.get();
  TestVariationsService test_service(std::move(test_notifier), &prefs_,
                                     GetMetricsStateManager(), true);

  raw_notifier->SetRequestsAllowedOverride(true);
  test_service.StartRepeatedVariationsSeedFetch();
  EXPECT_TRUE(test_service.fetch_attempted());
}

// Verifies that SetUpFieldTrials() starts the variations crash keys.
TEST_F(VariationsServiceTest, SetUpFieldTrialsStartsCrashKeys) {
  // Do not use the field trial testing config.
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableFieldTrialTestingConfig);
  // Clear the FeatureList and the FieldTrialList to simulate a new startup.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithNullFeatureAndFieldTrialLists();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  PlatformFieldTrials platform_field_trials;
  service.SetUpFieldTrials(/*variation_ids=*/{}, /*extra_overrides=*/{},
                           std::make_unique<base::FeatureList>(),
                           &platform_field_trials);
  // At the end of the test, remove the crash keys that SetUpFieldTrials()
  // creates.
  base::ScopedClosureRunner clear_crash_keys(
      base::BindOnce(&ClearCrashKeysInstanceForTesting));

  // The crash keys must show a trial that becomes active after the setup.
  base::FieldTrialList::CreateFieldTrial("CrashKeysTrial", "CrashKeysGroup")
      ->Activate();
  EXPECT_THAT(GetExperimentListInfo().experiment_list,
              ::testing::HasSubstr(ActiveGroupToString(
                  MakeActiveGroupId("CrashKeysTrial", "CrashKeysGroup"))));
}

TEST_F(VariationsServiceTest, SeedStoredWhenOKStatus) {
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  EXPECT_FALSE(service.seed_stored());

  service.test_url_loader_factory()->AddResponse(
      service.interception_url().spec(), SerializeSeed(CreateTestSeed()));
  service.set_intercepts_fetch(false);
  service.DoActualFetch();

  EXPECT_TRUE(service.seed_stored());
}

TEST_F(VariationsServiceTest, SeedNotStoredWhenNonOKStatus) {
  const net::HttpStatusCode non_ok_status_codes[] = {
      net::HTTP_NO_CONTENT,          net::HTTP_NOT_MODIFIED,
      net::HTTP_NOT_FOUND,           net::HTTP_INTERNAL_SERVER_ERROR,
      net::HTTP_SERVICE_UNAVAILABLE,
  };

  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);
  for (const net::HttpStatusCode code : non_ok_status_codes) {
    EXPECT_TRUE(prefs_.FindPreference(prefs::kVariationsCompressedSeed)
                    ->IsDefaultValue());
    service.test_url_loader_factory()->ClearResponses();
    service.test_url_loader_factory()->AddResponse(
        service.interception_url().spec(), "", code);
    service.DoActualFetch();

    EXPECT_TRUE(prefs_.FindPreference(prefs::kVariationsCompressedSeed)
                    ->IsDefaultValue());
  }
}

TEST_F(VariationsServiceTest, RequestGzipCompressedSeed) {
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);
  net::HttpRequestHeaders intercepted_headers;
  service.test_url_loader_factory()->AddResponse(
      service.interception_url().spec(), "");
  service.test_url_loader_factory()->SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        intercepted_headers = request.headers;
      }));
  service.DoActualFetch();

  EXPECT_THAT(intercepted_headers.GetHeader("A-IM"),
              ::testing::Optional(std::string("gzip")));
}

TEST_F(VariationsServiceTest, RequestDeltaCompressedSeed) {
  VariationsService::EnableFetchForTesting();

  std::string serialized_seed = SerializeSeed(CreateTestSeed());

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);
  net::HttpRequestHeaders intercepted_headers;
  service.test_url_loader_factory()->SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        intercepted_headers = request.headers;
      }));

  // Set a serial number to allow delta compression.
  service.set_latest_serial_number("abc");

  // Prepare a delta response that fails to store.
  service.set_seed_stores_succeed(false);
  AddOKResponseWithIM(service.interception_url(), serialized_seed, "x-bm",
                      service.test_url_loader_factory());
  service.DoActualFetch();

  // Make sure the initial request was generated with correct delta headers.
  EXPECT_THAT(intercepted_headers.GetHeader("A-IM"),
              ::testing::Optional(std::string("x-bm,gzip")));
  EXPECT_THAT(intercepted_headers.GetHeader("If-None-Match"),
              ::testing::Optional(std::string("abc")));

  // Do a retry.
  service.set_seed_stores_succeed(true);
  AddOKResponseWithIM(service.interception_url(), serialized_seed, "",
                      service.test_url_loader_factory());
  service.DoActualFetch();

  // The retry request should not request delta compression.
  EXPECT_THAT(intercepted_headers.GetHeader("A-IM"),
              ::testing::Optional(std::string("gzip")));
  // It should still provide the serial number.
  EXPECT_THAT(intercepted_headers.GetHeader("If-None-Match"),
              ::testing::Optional(std::string("abc")));
}

TEST_F(VariationsServiceTest, InstanceManipulations) {
  struct {
    std::string im;
    bool delta_compressed;
    bool gzip_compressed;
    bool seed_stored;
  } cases[] = {
      {"", false, false, true},
      {"gzip", false, true, true},
      {"x-bm", true, false, true},
      {"x-bm,gzip", true, true, true},
      {" x-bm, gzip", true, true, true},
      {"gzip,x-bm", false, false, false},
      {"deflate,x-bm,gzip", false, false, false},
  };

  std::string serialized_seed = SerializeSeed(CreateTestSeed());
  VariationsService::EnableFetchForTesting();
  for (const auto& test_case : cases) {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);
    service.set_intercepts_fetch(false);

    AddOKResponseWithIM(service.interception_url(), serialized_seed,
                        test_case.im, service.test_url_loader_factory());

    service.DoActualFetch();

    EXPECT_EQ(test_case.seed_stored, service.seed_stored());
    EXPECT_EQ(test_case.delta_compressed, service.delta_compressed_seed());
    EXPECT_EQ(test_case.gzip_compressed, service.gzip_compressed_seed());
  }
}

TEST_F(VariationsServiceTest, CountryHeader) {
  std::string serialized_seed = SerializeSeed(CreateTestSeed());
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  EXPECT_FALSE(service.seed_stored());
  service.set_intercepts_fetch(false);

  std::string headers("HTTP/1.1 200 OK\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->headers->SetHeader("X-Country", "test");
  head->headers->SetHeader("X-Geo-Level-1", "test-geo-level");
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(serialized_seed.size());
  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head), serialized_seed, status);

  service.DoActualFetch();

  EXPECT_TRUE(service.seed_stored());
  EXPECT_EQ("test", service.stored_country());
  EXPECT_EQ("test-geo-level", service.stored_geo_level());
}

TEST_F(VariationsServiceTest, CountryHeaderNotTrustedOverHTTP) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  std::string serialized_seed = SerializeSeed(CreateTestSeed());
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/false);
  EXPECT_FALSE(service.seed_stored());
  service.set_intercepts_fetch(false);

  std::string headers("HTTP/1.1 200 OK\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->headers->SetHeader("X-Country", "test");
  head->headers->SetHeader("X-Geo-Level-1", "test-geo-level");
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(serialized_seed.size());
  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head), serialized_seed, status);

  service.set_last_request_was_retry(false);
  service.set_insecure_url(service.interception_url());
  EXPECT_TRUE(service.CallMaybeRetryOverHTTP());
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(service.seed_stored());
  EXPECT_TRUE(service.stored_country().empty());
  EXPECT_TRUE(service.stored_geo_level().empty());
}

TEST_F(VariationsServiceTest, Observer_OnExperimentChangesDetected) {
  VariationsService service(
      std::make_unique<TestVariationsServiceClient>(),
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager());

  struct TestCase {
    int normal_count;
    int best_effort_count;
    int critical_count;
    int expected_best_effort_notifications;
    int expected_crtical_notifications;
  } cases[] = {
      {0, 0, 0, 0, 0},  {1, 0, 0, 0, 0}, {10, 0, 0, 0, 0}, {0, 1, 0, 1, 0},
      {0, 10, 0, 1, 0}, {0, 0, 1, 0, 1}, {0, 0, 10, 0, 1}, {0, 1, 1, 0, 1},
      {1, 1, 1, 0, 1},  {1, 1, 0, 1, 0}, {1, 0, 1, 0, 1},
  };

  for (const TestCase& test_case : cases) {
    TestVariationsServiceObserver observer;
    service.AddObserver(&observer);

    SeedSimulationResult result;
    result.normal_group_change_count = test_case.normal_count;
    result.kill_best_effort_group_change_count = test_case.best_effort_count;
    result.kill_critical_group_change_count = test_case.critical_count;
    service.NotifyExperimentChangesDetected(result);

    EXPECT_EQ(test_case.expected_best_effort_notifications,
              observer.best_effort_changes_notified());
    EXPECT_EQ(test_case.expected_crtical_notifications,
              observer.crticial_changes_notified());

    service.RemoveObserver(&observer);
  }
}

TEST_F(VariationsServiceTest, Observer_OnSeedFetched) {
  VariationsService::EnableFetchForTesting();
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_network_time_tracker(network_time_tracker());
  service.set_intercepts_fetch(false);

  TestVariationsServiceObserver observer;
  service.AddObserver(&observer);

  EXPECT_EQ(0, observer.seed_fetched_notified());

  // Simulating a successful seed store should trigger OnSeedFetched()
  // notification.
  service.OnSeedStoreResult(/*is_delta_compressed=*/false,
                            /*store_success=*/true, VariationsSeed());
  EXPECT_EQ(1, observer.seed_fetched_notified());

  // Failed seed store should not trigger OnSeedFetched() notification.
  service.OnSeedStoreResult(/*is_delta_compressed=*/false,
                            /*store_success=*/false, VariationsSeed());
  EXPECT_EQ(1, observer.seed_fetched_notified());

  // 304 response should not trigger OnSeedFetched() notification, even if geo
  // or date changes.
  std::string headers("HTTP/1.1 304 Not Modified\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->headers->SetHeader("Date",
                           net::HttpUtil::TimeFormatHTTP(base::Time::Now()));
  head->headers->SetHeader("X-Country", "us");
  head->headers->SetHeader("X-Geo-Level-1", "us-ca");
  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head), "",
      network::URLLoaderCompletionStatus());
  service.DoActualFetch();
  EXPECT_EQ(1, observer.seed_fetched_notified());

  service.RemoveObserver(&observer);
}

TEST_F(VariationsServiceTest, Observer_OnCountryOrAdminAreaChanged) {
  VariationsService::EnableFetchForTesting();
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_network_time_tracker(network_time_tracker());
  service.set_intercepts_fetch(false);

  TestVariationsServiceObserver observer;
  service.AddObserver(&observer);

  EXPECT_EQ(0, observer.country_or_admin_area_changed_notified());

  base::Time initial_time;
  ASSERT_TRUE(
      base::Time::FromUTCString("2024-01-01 00:00:00 UTC", &initial_time));
  prefs_.SetTime(prefs::kVariationsSeedDate, initial_time);

  auto add_response = [&](const std::string& status_line,
                          const std::string& body, base::Time date,
                          std::string_view country, std::string_view geo_level1,
                          std::string_view im = "") {
    auto head = network::mojom::URLResponseHead::New();
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(status_line + "\n\n"));
    head->headers->SetHeader("Date", net::HttpUtil::TimeFormatHTTP(date));
    if (!country.empty()) {
      head->headers->SetHeader("X-Country", country);
    }
    if (!geo_level1.empty()) {
      head->headers->SetHeader("X-Geo-Level-1", geo_level1);
    }
    if (!im.empty()) {
      head->headers->SetHeader("IM", im);
    }
    network::URLLoaderCompletionStatus status;
    status.decoded_body_length = base::ByteSize(body.size());
    service.test_url_loader_factory()->ClearResponses();
    service.test_url_loader_factory()->AddResponse(
        service.interception_url(), std::move(head), body, status);
  };

  // 304 response on the same day with no geo change should not trigger
  // OnCountryOrAdminAreaChanged() notification.
  add_response("HTTP/1.1 304 Not Modified", "", initial_time, "", "");
  service.DoActualFetch();
  EXPECT_EQ(0, observer.country_or_admin_area_changed_notified());

  // 304 response with updated geo headers should trigger
  // OnCountryOrAdminAreaChanged().
  add_response("HTTP/1.1 304 Not Modified", "", initial_time, "us", "us-ca");
  service.DoActualFetch();
  EXPECT_EQ(1, observer.country_or_admin_area_changed_notified());

  // Subsequent 304 response on the same day with identical geo headers should
  // not trigger OnCountryOrAdminAreaChanged().
  add_response("HTTP/1.1 304 Not Modified", "", initial_time, "us", "us-ca");
  service.DoActualFetch();
  EXPECT_EQ(1, observer.country_or_admin_area_changed_notified());

  // 304 response on a new UTC day should trigger OnCountryOrAdminAreaChanged()
  // even if geo headers are unchanged.
  add_response("HTTP/1.1 304 Not Modified", "", initial_time + base::Days(1),
               "us", "us-ca");
  service.DoActualFetch();
  EXPECT_EQ(2, observer.country_or_admin_area_changed_notified());

  // 200 response with updated geo headers on the same day should trigger
  // OnCountryOrAdminAreaChanged().
  std::string seed_data;
  ASSERT_TRUE(base::Base64Decode(kBase64SeedData, &seed_data));
  add_response("HTTP/1.1 200 OK", seed_data, initial_time + base::Days(1), "us",
               "us-ny");
  service.DoActualFetch();
  EXPECT_EQ(3, observer.country_or_admin_area_changed_notified());

  // 200 response with unsupported IM header should not update geo or notify.
  add_response("HTTP/1.1 200 OK", seed_data, initial_time + base::Days(2), "ca",
               "ca-on", "gzip,x-bm");
  service.DoActualFetch();
  EXPECT_EQ(3, observer.country_or_admin_area_changed_notified());
  EXPECT_EQ("us", service.GetLatestCountry());
  EXPECT_EQ("us-ny", service.GetLatestGeoLevel1());

  service.RemoveObserver(&observer);
}

TEST_F(VariationsServiceTest,
       SeedFetch_UpdatesCountryImmediatelyBeforeAsyncStoreCompletes) {
  std::string seed_data;
  ASSERT_TRUE(base::Base64Decode(kBase64SeedData, &seed_data));
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_network_time_tracker(network_time_tracker());
  service.set_intercepts_fetch(false);
  service.set_use_real_store_seed(true);

  std::string country_during_callback;
  std::string geo_during_callback;
  int seed_fetched_during_callback = -1;
  TestVariationsServiceObserver observer;
  observer.set_on_country_or_admin_area_changed_callback(
      base::BindLambdaForTesting([&]() {
        country_during_callback = service.GetLatestCountry();
        geo_during_callback = service.GetLatestGeoLevel1();
        seed_fetched_during_callback = observer.seed_fetched_notified();
      }));
  service.AddObserver(&observer);

  base::Time initial_time;
  ASSERT_TRUE(
      base::Time::FromUTCString("2024-01-01 00:00:00 UTC", &initial_time));

  auto add_seed_response = [&](base::Time date, std::string_view country,
                               std::string_view geo_level1,
                               std::string_view body,
                               std::string_view signature) {
    auto head = network::mojom::URLResponseHead::New();
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders("HTTP/1.1 200 OK\n\n"));
    head->headers->SetHeader("Date", net::HttpUtil::TimeFormatHTTP(date));
    head->headers->SetHeader("X-Seed-Signature", signature);
    head->headers->SetHeader("X-Country", country);
    head->headers->SetHeader("X-Geo-Level-1", geo_level1);
    network::URLLoaderCompletionStatus status;
    status.decoded_body_length = base::ByteSize(body.size());
    service.test_url_loader_factory()->ClearResponses();
    service.test_url_loader_factory()->AddResponse(
        service.interception_url(), std::move(head), std::string(body), status);
  };

  // Both geo and day changed (no prior seed date or country). Country/geo must
  // be exposed and notified synchronously before async BEST_EFFORT seed storage
  // completes, without double-notifying when `OnSeedStoreResult()` runs.
  add_seed_response(initial_time, "us", "us-ca", seed_data,
                    kBase64SeedSignature);
  service.DoActualFetch();

  EXPECT_EQ("us", country_during_callback);
  EXPECT_EQ("us-ca", geo_during_callback);
  EXPECT_EQ(0, seed_fetched_during_callback);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.seed_fetched_notified() == 1; }));

  EXPECT_EQ(1, observer.seed_fetched_notified());
  EXPECT_EQ(1, observer.country_or_admin_area_changed_notified());
  EXPECT_EQ("us", service.GetLatestCountry());
  EXPECT_EQ("us-ca", service.GetLatestGeoLevel1());

  // Same geo on a new UTC day should notify immediately before async seed
  // storage completes and not double-notify once `OnSeedStoreResult()` runs.
  add_seed_response(initial_time + base::Days(1), "us", "us-ca", seed_data,
                    kBase64SeedSignature);
  service.DoActualFetch();

  EXPECT_EQ(1, seed_fetched_during_callback);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.seed_fetched_notified() == 2; }));

  EXPECT_EQ(2, observer.seed_fetched_notified());
  EXPECT_EQ(2, observer.country_or_admin_area_changed_notified());

  // Same geo on the same UTC day should not notify either synchronously or on
  // completion.
  add_seed_response(initial_time + base::Days(1), "us", "us-ca", seed_data,
                    kBase64SeedSignature);
  service.DoActualFetch();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.seed_fetched_notified() == 3; }));

  EXPECT_EQ(3, observer.seed_fetched_notified());
  EXPECT_EQ(2, observer.country_or_admin_area_changed_notified());

  // Updated geo with an invalid seed should still update country/geo and fire
  // `OnCountryOrAdminAreaChanged()`, even though seed validation/storage fails.
  add_seed_response(initial_time + base::Days(1), "ca", "ca-on",
                    "invalid seed data", "invalid signature");
  service.DoActualFetch();

  EXPECT_EQ("ca", country_during_callback);
  EXPECT_EQ("ca-on", geo_during_callback);
  EXPECT_EQ(3, seed_fetched_during_callback);
  EXPECT_EQ(3, observer.country_or_admin_area_changed_notified());

  task_environment_.RunUntilIdle();

  EXPECT_EQ(3, observer.seed_fetched_notified());
  EXPECT_EQ(3, observer.country_or_admin_area_changed_notified());
  EXPECT_EQ("ca", service.GetLatestCountry());
  EXPECT_EQ("ca-on", service.GetLatestGeoLevel1());

  service.RemoveObserver(&observer);
}

TEST_F(VariationsServiceTest, GetStoredPermanentCountry) {
  struct {
    // The command line overridden country, empty if the
    // kVariationsOverrideCountry switch isn't passed in
    const std::string override_country;
    // The old overridden country, empty string if the pref isn't set initially.
    const std::string permanent_overridden_country_before;
    // Comma separated list, NULL if the pref isn't set initially.
    const std::string permanent_consistency_country_before;
    const std::string expected_country;
  } test_cases[] = {
      // clang-format off
      {"", "", "<VERSION>,us", "us"},
      {"", "us", "<VERSION>,us", "us"},
      {"", "ca", "<VERSION>,us", "ca"},
      {"", "ca", "", "ca"},
      {"gb", "", "<VERSION>,us", "gb"},
      {"gb", "us", "<VERSION>,us", "gb"},
      {"gb", "ca", "<VERSION>,us", "gb"},
      {"gb", "ca", "", "gb"},
      // clang-format on
  };

  for (const auto& test : test_cases) {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);

    if (!test.override_country.empty()) {
      base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
          switches::kVariationsOverrideCountry, test.override_country);
    }

    if (test.permanent_overridden_country_before.empty()) {
      prefs_.ClearPref(prefs::kVariationsPermanentOverriddenCountry);
    } else {
      prefs_.SetString(prefs::kVariationsPermanentOverriddenCountry,
                       test.permanent_overridden_country_before);
    }

    if (test.permanent_consistency_country_before.empty()) {
      prefs_.ClearPref(prefs::kVariationsPermanentConsistencyCountry);
    } else {
      std::string version_number(version_info::GetVersionNumber());
      base::ListValue list_value;
      for (const std::string& component :
           base::SplitString(test.permanent_consistency_country_before, ",",
                             base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL)) {
        if (component == "<VERSION>") {
          // Replace version placeholder
          list_value.Append(version_number);
        } else {
          list_value.Append(component);
        }
      }
      prefs_.SetList(prefs::kVariationsPermanentConsistencyCountry,
                     std::move(list_value));
    }

    // GetClientFilterableStateForVersion needs to be called before
    // service.GetStoredPermanentCountry can be used in tests.
    service.GetClientFilterableStateForVersion();

    EXPECT_EQ(test.expected_country, service.GetStoredPermanentCountry())
        << test.override_country << ", "
        << test.permanent_overridden_country_before << ", "
        << test.permanent_consistency_country_before;
  }
}

TEST_F(VariationsServiceTest, OverrideStoredPermanentCountry) {
  const std::string kPrefCa = "ca";
  const std::string kPrefUs = "us";

  struct {
    // The old overridden country, empty string if the pref isn't set initially.
    const std::string pref_value_before;
    const std::string country_code_override;
    // The expected override country.
    const std::string expected_pref_value_after;
    // Is the pref expected to be updated or not.
    const bool has_updated;
  } test_cases[] = {
      {kPrefUs, "ca", kPrefCa, true},  {kPrefUs, "CA", kPrefCa, true},
      {kPrefUs, "us", kPrefUs, false}, {kPrefUs, "", "", true},
      {"", "ca", kPrefCa, true},
  };

  for (const auto& test : test_cases) {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);

    if (test.pref_value_before.empty()) {
      prefs_.ClearPref(prefs::kVariationsPermanentOverriddenCountry);
    } else {
      prefs_.SetString(prefs::kVariationsPermanentOverriddenCountry,
                       test.pref_value_before);
    }

    EXPECT_EQ(test.has_updated, service.OverrideStoredPermanentCountry(
                                    test.country_code_override))
        << test.pref_value_before << ", " << test.country_code_override;

    const std::string pref_value =
        prefs_.GetString(prefs::kVariationsPermanentOverriddenCountry);
    EXPECT_EQ(test.expected_pref_value_after, pref_value)
        << test.pref_value_before << ", " << test.country_code_override;
  }
}

TEST_F(VariationsServiceTest, GetLatestGeoLevel1) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  prefs_.SetString(prefs::kVariationsGeoLevel1, "us-ca");
  EXPECT_EQ("us-ca", service.GetLatestGeoLevel1());
}

TEST_F(VariationsServiceTest, OverrideLatestGeoLevel1) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  prefs_.SetString(prefs::kVariationsGeoLevel1, "us-ca");
  EXPECT_EQ("us-ca", service.GetLatestGeoLevel1());

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kVariationsOverrideGeoLevel1, "US-NY");

  EXPECT_EQ("us-ny", service.GetLatestGeoLevel1());
}

struct VariationsServiceSafeModeFetchTestCase {
  metrics::StartupVisibility visibility;
  int expected_streak;
};

class VariationsServiceSafeModeFetchTest
    : public VariationsServiceTest,
      public ::testing::WithParamInterface<
          VariationsServiceSafeModeFetchTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    VariationsServiceSafeModeFetchTest,
    ::testing::Values(
        VariationsServiceSafeModeFetchTestCase{
            .visibility = metrics::StartupVisibility::kUnknown,
            .expected_streak = 2},
        VariationsServiceSafeModeFetchTestCase{
            .visibility = metrics::StartupVisibility::kForeground,
            .expected_streak = 2},
        VariationsServiceSafeModeFetchTestCase{
            .visibility = metrics::StartupVisibility::kBackground,
            .expected_streak = 1}));

TEST_P(VariationsServiceSafeModeFetchTest, RecordFetchStarted) {
  const VariationsServiceSafeModeFetchTestCase& test_case = GetParam();
  prefs_.SetInteger(prefs::kVariationsFailedToFetchSeedStreak, 1);
  VariationsService::EnableFetchForTesting();

  // Create a variations service with the given visibility and start the fetch.
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(test_case.visibility), true);
  service.set_intercepts_fetch(false);
  service.DoActualFetch();

  EXPECT_EQ(test_case.expected_streak,
            prefs_.GetInteger(prefs::kVariationsFailedToFetchSeedStreak));
}

TEST_F(VariationsServiceTest, SafeMode_SuccessfulFetchClearsFailureStreaks) {
  prefs_.SetInteger(prefs::kVariationsCrashStreak, 2);
  prefs_.SetInteger(prefs::kVariationsFailedToFetchSeedStreak, 1);

  VariationsService::EnableFetchForTesting();

  std::unique_ptr<net::test::MockNetworkChangeNotifier>
      network_change_notifier = net::test::MockNetworkChangeNotifier::Create();

  // Create a variations service and perform a successful fetch.
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);

  std::string response;
  ASSERT_TRUE(base::Base64Decode(kBase64SeedData, &response));

  std::string headers("HTTP/1.1 200 OK\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->headers->SetHeader("X-Seed-Signature", kBase64SeedSignature);
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(response.size());
  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head), response, status);

  service.DoActualFetch();

  // Verify that the streaks were reset.
  EXPECT_EQ(0, prefs_.GetInteger(prefs::kVariationsCrashStreak));
  EXPECT_EQ(0, prefs_.GetInteger(prefs::kVariationsFailedToFetchSeedStreak));
}

TEST_F(VariationsServiceTest, SafeMode_NotModifiedFetchClearsFailureStreaks) {
  prefs_.SetInteger(prefs::kVariationsCrashStreak, 2);
  prefs_.SetInteger(prefs::kVariationsFailedToFetchSeedStreak, 1);
  VariationsService::EnableFetchForTesting();

  // Create a variations service and perform a successful fetch.
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);

  std::string headers("HTTP/1.1 304 Not Modified\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  network::URLLoaderCompletionStatus status;
  service.test_url_loader_factory()->AddResponse(service.interception_url(),
                                                 std::move(head), "", status);

  service.DoActualFetch();

  EXPECT_EQ(0, prefs_.GetInteger(prefs::kVariationsCrashStreak));
  EXPECT_EQ(0, prefs_.GetInteger(prefs::kVariationsFailedToFetchSeedStreak));
}

TEST_F(VariationsServiceTest,
       NotModifiedOverHttpsUpdatesSeedDateAndLogsChange) {
  base::Time initial_time;
  ASSERT_TRUE(
      base::Time::FromUTCString("2024-01-01 00:00:00 UTC", &initial_time));
  prefs_.SetTime(prefs::kVariationsSeedDate, initial_time);
  prefs_.SetTime(prefs::kVariationsLastFetchTime, initial_time);
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_network_time_tracker(network_time_tracker());
  service.set_intercepts_fetch(false);

  const base::Time new_date = initial_time + base::Days(1);
  std::string headers("HTTP/1.1 304 Not Modified\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->headers->SetHeader("Date", net::HttpUtil::TimeFormatHTTP(new_date));
  head->headers->SetHeader("X-Country", "us");
  head->headers->SetHeader("X-Geo-Level-1", "us-ca");
  network::URLLoaderCompletionStatus status;
  service.test_url_loader_factory()->AddResponse(service.interception_url(),
                                                 std::move(head), "", status);

  base::HistogramTester histogram_tester;
  service.DoActualFetch();

  EXPECT_EQ(new_date, prefs_.GetTime(prefs::kVariationsSeedDate));
  EXPECT_NE(initial_time, prefs_.GetTime(prefs::kVariationsLastFetchTime));
  EXPECT_EQ("us", prefs_.GetString(prefs::kVariationsCountry));
  EXPECT_EQ("us-ca", prefs_.GetString(prefs::kVariationsGeoLevel1));
  EXPECT_EQ("us", service.GetLatestCountry());
  EXPECT_EQ("us-ca", service.GetLatestGeoLevel1());
  histogram_tester.ExpectUniqueSample("Variations.SeedDateChange",
                                      UpdateSeedDateResult::kNewDay, 1);
}

TEST_F(VariationsServiceTest, NotModifiedOverHttpRetryDoesNotUpdateState) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  // Set a fixed past reference date (2024-01-01 00:00:00 UTC).
  base::Time initial_time;
  ASSERT_TRUE(
      base::Time::FromUTCString("2024-01-01 00:00:00 UTC", &initial_time));
  prefs_.SetInteger(prefs::kVariationsCrashStreak, 2);
  prefs_.SetInteger(prefs::kVariationsFailedToFetchSeedStreak, 1);
  prefs_.SetTime(prefs::kVariationsSeedDate, initial_time);
  prefs_.SetTime(prefs::kVariationsLastFetchTime, initial_time);
  prefs_.SetString(prefs::kVariationsCountry, "us");
  prefs_.SetString(prefs::kVariationsGeoLevel1, "us-ca");
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/false);
  service.set_intercepts_fetch(false);

  std::string headers("HTTP/1.1 304 Not Modified\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  // Set a spoofed Date and geo headers on the insecure HTTP response.
  head->headers->SetHeader(
      "Date", net::HttpUtil::TimeFormatHTTP(initial_time + base::Days(30)));
  head->headers->SetHeader("X-Country", "spoofed-country");
  head->headers->SetHeader("X-Geo-Level-1", "spoofed-geo");
  network::URLLoaderCompletionStatus status;
  service.test_url_loader_factory()->AddResponse(service.interception_url(),
                                                 std::move(head), "", status);

  service.set_last_request_was_retry(false);
  service.set_insecure_url(service.interception_url());
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(service.CallMaybeRetryOverHTTP());
  base::RunLoop().RunUntilIdle();

  // A 304 received over the HTTP retry should not be treated as confirmation
  // that the stored seed is current, so the seed date should not be updated.
  // However, since we successfully reached the server, the last fetch time
  // and failure streaks should be updated (using the local time, which cannot
  // be spoofed).
  EXPECT_EQ(0, prefs_.GetInteger(prefs::kVariationsCrashStreak));
  EXPECT_EQ(0, prefs_.GetInteger(prefs::kVariationsFailedToFetchSeedStreak));
  EXPECT_EQ(initial_time, prefs_.GetTime(prefs::kVariationsSeedDate));
  EXPECT_NE(initial_time, prefs_.GetTime(prefs::kVariationsLastFetchTime));
  EXPECT_EQ("us", prefs_.GetString(prefs::kVariationsCountry));
  EXPECT_EQ("us-ca", prefs_.GetString(prefs::kVariationsGeoLevel1));
  // The untrusted Date header is ignored, so the fetch records "No new date".
  histogram_tester.ExpectUniqueSample("Variations.SeedDateChange",
                                      UpdateSeedDateResult::kNoNewDate, 1);
}

TEST_F(VariationsServiceTest, SeedDateIgnoredOverHttpRetry) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kAcceptEmptySeedSignatureForTesting);

  // Set a fixed past reference date (2024-01-01 00:00:00 UTC).
  base::Time initial_time;
  ASSERT_TRUE(
      base::Time::FromUTCString("2024-01-01 00:00:00 UTC", &initial_time));
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/false);
  service.set_intercepts_fetch(false);
  service.set_use_real_store_seed(true);

  // Store a latest seed with the initial date. A seed date without a stored
  // seed is not a real state. On Android, the seed store reads the latest seed
  // before each store and clears the seed date when no latest seed exists.
  service.GetSeedStoreForTesting()->StoreSeedData(
      base::DoNothing(), SerializeSeed(CreateTestSeed()),
      /*base64_seed_signature=*/std::string(), /*country_code=*/std::string(),
      /*geo_level1=*/std::string(), initial_time,
      /*is_delta_compressed=*/false, /*is_gzip_compressed=*/false,
      /*require_synchronous=*/true);
  ASSERT_EQ(initial_time, prefs_.GetTime(prefs::kVariationsSeedDate));
  prefs_.SetTime(prefs::kVariationsLastFetchTime, initial_time);

  // Return 200 OK with a spoofed Date header in the future.
  std::string headers("HTTP/1.1 200 OK\n\n");
  auto head = network::mojom::URLResponseHead::New();
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  // Set a spoofed Date header in the future relative to initial_time.
  head->headers->SetHeader(
      "Date", net::HttpUtil::TimeFormatHTTP(initial_time + base::Days(30)));
  network::URLLoaderCompletionStatus status;
  std::string seed_body = SerializeSeed(CreateTestSeed());
  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head), seed_body, status);

  service.set_last_request_was_retry(false);
  service.set_insecure_url(service.interception_url());
  EXPECT_TRUE(service.CallMaybeRetryOverHTTP());
  task_environment_.RunUntilIdle();

  // Check that the service discards the untrusted Date header and preserves the
  // stored seed date.
  EXPECT_EQ(base::Time(), service.stored_date());
  EXPECT_EQ(initial_time, prefs_.GetTime(prefs::kVariationsSeedDate));
}

TEST_F(VariationsServiceTest, FieldTrialCreatorInitializedCorrectly) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  // Call will crash in service's VariationsFieldTrialCreator if not initialized
  // correctly.
  service.GetClientFilterableStateForVersion();
}

TEST_F(VariationsServiceTest, DoNotRetryOverHTTPByDefault) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(true);
  service.set_last_request_was_retry(false);
  service.set_insecure_url(GURL("http://example.test"));
  EXPECT_FALSE(service.CallMaybeRetryOverHTTP());
  EXPECT_FALSE(service.fetch_attempted());
}

TEST_F(VariationsServiceTest, RetryOverHTTPIfURLisSet) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(true);
  service.set_last_request_was_retry(false);
  service.set_insecure_url(GURL("http://example.test"));
  EXPECT_TRUE(service.CallMaybeRetryOverHTTP());
  EXPECT_TRUE(service.fetch_attempted());
}

TEST_F(VariationsServiceTest, RetryOverHTTPWithBackgroundEncryption) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(true);
  service.set_last_request_was_retry(false);
  service.set_insecure_url(GURL("http://example.test"));
  service.set_latest_serial_number("test_serial_number");

  base::RunLoop run_loop;
  service.set_fetch_intercepted_callback(run_loop.QuitClosure());

  // The retry should be initiated, but the actual fetch is delayed
  // because encryption happens on a background thread.
  EXPECT_TRUE(service.CallMaybeRetryOverHTTP());
  EXPECT_FALSE(service.fetch_attempted());

  // Run the loop until the background task and reply callback execute.
  run_loop.Run();

  EXPECT_TRUE(service.fetch_attempted());
  EXPECT_NE(service.last_header_serial_number(), "test_serial_number");
  std::string decoded;
  EXPECT_TRUE(
      base::Base64Decode(service.last_header_serial_number(), &decoded));
}

TEST_F(VariationsServiceTest, DoNotRetryAfterARetry) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(true);
  service.set_last_request_was_retry(true);
  service.set_insecure_url(GURL("http://example.test"));
  EXPECT_FALSE(service.CallMaybeRetryOverHTTP());
  EXPECT_FALSE(service.fetch_attempted());
}

TEST_F(VariationsServiceTest, DoNotRetryIfInsecureURLIsHTTPS) {
  base::test::ScopedFeatureList scoped_feature_list(kVariationsHttpFallback);
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(true);
  service.set_last_request_was_retry(false);
  service.set_insecure_url(GURL("https://example.test"));
  EXPECT_FALSE(service.CallMaybeRetryOverHTTP());
  EXPECT_FALSE(service.fetch_attempted());
}

TEST_F(VariationsServiceTest, SeedStoredWhenRedirected) {
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  EXPECT_FALSE(service.seed_stored());

  net::RedirectInfo redirect_info;
  redirect_info.status_code = 301;
  redirect_info.new_url = service.interception_url();
  network::TestURLLoaderFactory::Redirects redirects;
  redirects.push_back({redirect_info, network::mojom::URLResponseHead::New()});

  auto head = network::CreateURLResponseHead(net::HTTP_OK);

  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head),
      SerializeSeed(CreateTestSeed()), network::URLLoaderCompletionStatus(),
      std::move(redirects));

  service.set_intercepts_fetch(false);
  service.DoActualFetch();
  EXPECT_TRUE(service.seed_stored());
}

TEST_F(VariationsServiceTest, NullResponseReceivedWithHTTPOk) {
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);

  std::string response;
  ASSERT_TRUE(base::Base64Decode(kBase64SeedData, &response));

  std::string headers("HTTP/1.1 200 OK\n\n");
  auto head = network::mojom::URLResponseHead::New();
  auto http_response_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->headers = http_response_headers;
  EXPECT_EQ(net::HTTP_OK, http_response_headers->response_code());
  http_response_headers->SetHeader("X-Seed-Signature", kBase64SeedSignature);
  // Set ERR_FAILED status code despite the 200 response code.
  network::URLLoaderCompletionStatus status(net::ERR_FAILED);
  status.decoded_body_length = base::ByteSize(response.size());
  service.test_url_loader_factory()->AddResponse(
      service.interception_url(), std::move(head), response, status,
      network::TestURLLoaderFactory::Redirects(),
      // We pass the flag below to preserve the 200 code with an error response.
      network::TestURLLoaderFactory::kSendHeadersOnNetworkError);
  EXPECT_EQ(net::HTTP_OK, http_response_headers->response_code());

  base::HistogramTester histogram_tester;
  service.DoActualFetch();
  EXPECT_FALSE(service.seed_stored());
  histogram_tester.ExpectUniqueSample("Variations.SeedFetchResponseOrErrorCode",
                                      net::ERR_FAILED, 1);
}

TEST_F(VariationsServiceTest, VariationsServiceStartsRequestOnNetworkChange) {
  // Verifies VariationsService does a request when network status changes from
  // none to connected. This is a regression test for https://crbug.com/826930.
  VariationsService::EnableFetchForTesting();
  network_tracker_->SetConnectionType(
      net::NetworkChangeNotifier::ConnectionType::CONNECTION_NONE);
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);
  service.CancelCurrentRequestForTesting();
  base::RunLoop().RunUntilIdle();
  // Simulate starting Chrome browser.
  service.StartRepeatedVariationsSeedFetchForTesting();
  const int initial_request_count = service.request_count();
  // The variations seed can not be fetched if disconnected. So even we start
  // repeated variations seed fetch (on Chrome start), no requests will be made.
  EXPECT_EQ(0, initial_request_count);

  service.GetResourceRequestAllowedNotifierForTesting()
      ->SetObserverRequestedForTesting(true);
  network_tracker_->SetConnectionType(
      net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);
  base::RunLoop().RunUntilIdle();

  const int final_request_count = service.request_count();
  // The request will be made once Chrome gets online.
  EXPECT_EQ(initial_request_count + 1, final_request_count);
}

VariationsSeed CreateTestRuntimeMutableSeed(
    const std::string& study_name,
    const std::string& experiment_name,
    const std::vector<std::string>& enable_features,
    const std::vector<std::string>& disable_features,
    const std::string& default_experiment_name = "",
    int probability_weight = 100) {
  VariationsSeed seed;
  Study* study = seed.add_study();
  study->set_name(study_name);
  study->set_default_experiment_name(default_experiment_name.empty()
                                         ? experiment_name
                                         : default_experiment_name);
  study->set_runtime_mutable(true);
  study->set_activation_type(Study::ACTIVATE_ON_STARTUP);
  study->set_consistency(Study::PERMANENT);
  Study_Experiment* experiment = study->add_experiment();
  experiment->set_name(experiment_name);
  experiment->set_probability_weight(probability_weight);

  if (!enable_features.empty() || !disable_features.empty()) {
    Study_Experiment_FeatureAssociation* feature_association =
        experiment->mutable_feature_association();
    for (const std::string& feature : enable_features) {
      feature_association->add_enable_feature(feature);
    }
    for (const std::string& feature : disable_features) {
      feature_association->add_disable_feature(feature);
    }
  }

  return seed;
}

// Verifies that SimulateAndApplyRuntimeMutableChanges is called when a seed is
// stored successfully.
TEST_F(VariationsServiceTest,
       SimulateAndApplyRuntimeMutableChanges_CalledOnSeedStore) {
  VariationsService::EnableFetchForTesting();

  // A successful seed store should trigger a runtime mutation simulation.
  {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);

    EXPECT_FALSE(service.seed_stored());
    EXPECT_FALSE(service.runtime_simulation_called());

    service.test_url_loader_factory()->AddResponse(
        service.interception_url().spec(), SerializeSeed(CreateTestSeed()));
    service.set_intercepts_fetch(false);
    service.DoActualFetch();

    EXPECT_TRUE(service.seed_stored());
    EXPECT_TRUE(service.runtime_simulation_called());
  }

  // But not a failed store.
  {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);

    EXPECT_FALSE(service.seed_stored());
    EXPECT_FALSE(service.runtime_simulation_called());

    service.set_seed_stores_succeed(false);
    service.test_url_loader_factory()->AddResponse(
        service.interception_url().spec(), SerializeSeed(CreateTestSeed()));
    service.set_intercepts_fetch(false);
    service.DoActualFetch();

    EXPECT_FALSE(service.runtime_simulation_called());
  }
}

// Verifies that simulation is not applied to non-runtime mutable configs.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NonRuntimeMutableConfig) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {},
        {kTestRuntimeFeatureA.name, kTestRegularFeature.name});
    seed.mutable_study(0)->set_runtime_mutable(false);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectTotalCount(kPrepareRuntimeMutableChangesResultMetric,
                                      0);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that policy restrictions apply to runtime mutable changes.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_PolicyRestriction) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // Case 1: When policy restriction is set to ALL, runtime mutable changes
    // should be filtered out and not applied.
    prefs_.SetInteger(prefs::kVariationsRestrictionsByPolicy,
                      static_cast<int>(RestrictionPolicy::ALL));
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectTotalCount(kPrepareRuntimeMutableChangesResultMetric,
                                      0);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }

  {
    // Case 2: When policy restriction is NO_RESTRICTIONS, runtime mutable
    // changes should be applied normally.
    prefs_.SetInteger(prefs::kVariationsRestrictionsByPolicy,
                      static_cast<int>(RestrictionPolicy::NO_RESTRICTIONS));
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Group1");
  }
}

// Verifies that null simulation results are not applied.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_NotNull) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name},
        /*default_experiment_name=*/"", /*probability_weight=*/0);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSimulatedGroupIsNull, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that features can be enabled and disabled at runtime.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_EnablementAndKillswitch) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureD,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));

  {
    // Case 1: Specifies a mix of features to enable and disable.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {kTestRuntimeFeatureD.name},
        {kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Group1");
    EXPECT_FALSE(override->overridden_trial());
  }

  {
    // Case 2: Only specifies features to enable. This re-enables the feature
    // disabled by case 1.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group2",
        {kTestRuntimeFeatureB.name, kTestRuntimeFeatureD.name}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Group2");
    EXPECT_FALSE(override->overridden_trial());
  }

  {
    // Case 3: Only specifies features to disable. This killswitches both
    // features previously enabled by case 2.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group3", {},
        {kTestRuntimeFeatureB.name, kTestRuntimeFeatureD.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Group3");
    // This is not overriding any specific trial since the feature was simply
    // ENABLED_BY_DEFAULT / DISABLED_BY_DEFAULT and not controlled by any field
    // trial.
    EXPECT_FALSE(override->overridden_trial());
  }

  {
    // Case 4: Specifies no features. This should work.
    base::HistogramTester histogram_tester;
    VariationsSeed seed =
        CreateTestRuntimeMutableSeed("MyStudyNoFeatures", "Group4", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudyNoFeatures");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Group4");
    EXPECT_FALSE(override->overridden_trial());
  }
}

// Verifies that no-op field trials can be runtime overridden by no-op runtime
// overrides.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NoOpFieldTrialOverride) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  // Create a no-op FieldTrial at startup with no features associated.
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("NoOpStudy", "Default");
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // 1. Attempt to override the no-op study with a runtime mutable experiment
    // that specifies features. It should not be applied.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "NoOpStudy", "Disable", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kTrialNameCollision, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  }

  {
    // 2. Attempt to override the no-op study with a runtime override specifying
    // no features. This should succeed.
    base::HistogramTester histogram_tester;
    VariationsSeed seed =
        CreateTestRuntimeMutableSeed("NoOpStudy", "NewDefault", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    // A new override should be active.
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "NoOpStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "NewDefault");
    EXPECT_EQ(override_info->overridden_trial(), trial);
  }

  {
    // 3. Attempt yet again to override the no-op study with a runtime mutable
    // experiment that specifies features. It should not be applied.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "NoOpStudy", "Disable", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kTrialNameCollision, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    // Previous override should still be active.
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "NoOpStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "NewDefault");
    EXPECT_EQ(override_info->overridden_trial(), trial);
  }

  {
    // 4. For good measure, attempt again to override the no-op study with a new
    // no-op runtime override. This should succeed.
    base::HistogramTester histogram_tester;
    VariationsSeed seed =
        CreateTestRuntimeMutableSeed("NoOpStudy", "EvenNewerDefault", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    // The new override should be active.
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "NoOpStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "EvenNewerDefault");
    EXPECT_EQ(override_info->overridden_trial(), trial);
  }
}

// Verifies no-op runtime overrides can be applied, even if they don't override
// any existing FieldTrial.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_NoOpOverride) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // 1. Attempt to apply a no-op runtime override that does not override any
    // existing trial. This should succeed.
    base::HistogramTester histogram_tester;
    VariationsSeed seed =
        CreateTestRuntimeMutableSeed("NoOpStudy", "Default", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FieldTrialList::Find("NoOpStudy"));
    // The new override should be active.
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "NoOpStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "Default");
    EXPECT_FALSE(override_info->overridden_trial());
  }

  {
    // 2. Attempt to override the no-op study with a runtime mutable
    // experiment that specifies features. It should not be applied.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "NoOpStudy", "Disable", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kTrialNameCollision, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    // Previous override should still be active.
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "NoOpStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "Default");
    EXPECT_FALSE(override_info->overridden_trial());
  }

  {
    // 3. For good measure, attempt again to override the no-op study with a new
    // no-op runtime override. This should succeed.
    base::HistogramTester histogram_tester;
    VariationsSeed seed =
        CreateTestRuntimeMutableSeed("NoOpStudy", "NewDefault", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    // The new override should be active.
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "NoOpStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "NewDefault");
    EXPECT_FALSE(override_info->overridden_trial());
  }
}

// Verifies that unhandled activation types cannot be applied.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_InvalidActivationType) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    seed.mutable_study(0)->set_activation_type(Study::STICKY_AFTER_QUERY);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kInvalidActivationType, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that ACTIVATE_ON_QUERY studies can be applied and start inactive,
// activating only upon query.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_ActivateOnQuery) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    seed.mutable_study(0)->set_activation_type(Study::ACTIVATE_ON_QUERY);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    const auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override_info != nullptr);
    EXPECT_EQ(override_info->trial_name(), "MyStudy");
    EXPECT_EQ(override_info->group_name(), "Group1");
    // Starts inactive because activation type is ACTIVATE_ON_QUERY.
    EXPECT_FALSE(override_info->is_active());
    EXPECT_FALSE(base::RuntimeFieldTrialOverrides::GetInstance()
                     ->IsRuntimeOverrideActive("MyStudy"));

    base::FieldTrial::ActiveGroups active_groups;
    base::FieldTrialList::GetActiveFieldTrialGroups(
        &active_groups, /*include_runtime_overrides=*/true);
    for (const auto& group : active_groups) {
      EXPECT_NE(group.trial_name, "MyStudy");
    }

    // Feature query activates the override.
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::RuntimeFieldTrialOverrides::GetInstance()
                    ->IsRuntimeOverrideActive("MyStudy"));

    active_groups.clear();
    base::FieldTrialList::GetActiveFieldTrialGroups(
        &active_groups, /*include_runtime_overrides=*/true);
    bool found = false;
    for (const auto& group : active_groups) {
      if (group.trial_name == "MyStudy") {
        EXPECT_EQ(group.group_name, "Group1");
        found = true;
      }
    }
    EXPECT_TRUE(found);
  }
}

// Verifies that ACTIVATE_ON_QUERY resets the activation state if overriding an
// already-active trial: the previous trial is suppressed, the override starts
// inactive, and is activated upon query.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ActivateOnQuery_ResetActivation) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Killswitch", "Disabled50");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_DISABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Query initially to activate the trial.
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  {
    base::FieldTrial::ActiveGroups active_groups;
    base::FieldTrialList::GetActiveFieldTrialGroups(
        &active_groups, /*include_runtime_overrides=*/true);
    bool found = false;
    for (const auto& group : active_groups) {
      if (group.trial_name == "Killswitch") {
        EXPECT_EQ(group.group_name, "Disabled50");
        found = true;
      }
    }
    EXPECT_TRUE(found);
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled100", {}, {kTestRuntimeFeatureA.name});
    seed.mutable_study(0)->set_activation_type(Study::ACTIVATE_ON_QUERY);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);

    const auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override_info != nullptr);
    EXPECT_FALSE(override_info->is_active());
    EXPECT_FALSE(base::RuntimeFieldTrialOverrides::GetInstance()
                     ->IsRuntimeOverrideActive("Killswitch"));

    // Neither the overridden trial nor the new inactive override is in active
    // groups.
    base::FieldTrial::ActiveGroups active_groups;
    base::FieldTrialList::GetActiveFieldTrialGroups(
        &active_groups, /*include_runtime_overrides=*/true);
    for (const auto& group : active_groups) {
      EXPECT_NE(group.trial_name, "Killswitch");
    }

    // Querying activates the override.
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::RuntimeFieldTrialOverrides::GetInstance()
                    ->IsRuntimeOverrideActive("Killswitch"));

    active_groups.clear();
    base::FieldTrialList::GetActiveFieldTrialGroups(
        &active_groups, /*include_runtime_overrides=*/true);
    bool found = false;
    for (const auto& group : active_groups) {
      if (group.trial_name == "Killswitch") {
        EXPECT_EQ(group.group_name, "Disabled100");
        found = true;
      }
    }
    EXPECT_TRUE(found);
  }
}

// Verifies the typical case where a client that is not in a study at all has a
// runtime-mutable study applied and falls into a "Default" group (e.g. a study
// that is 1% Enabled, 1% Control, 98% Default). The "Default" group should be
// associated with the study's features using `OVERRIDE_USE_DEFAULT`, so that:
// 1. The `ACTIVATE_ON_QUERY` runtime override is activated when any of those
//    features are queried.
// 2. `FeatureList` tracks that the features are controlled by the study, so
//    that the client can later move to another group (e.g. when the study is
//    ramped up).
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_NewStudyDefaultGroup) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureD,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // The client is not in "MyStudy" at startup.
  ASSERT_FALSE(base::FieldTrialList::Find("MyStudy"));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));

  // Creates a seed for an ACTIVATE_ON_QUERY "MyStudy" study with "Enabled"
  // (disables kTestRuntimeFeatureB and enables kTestRuntimeFeatureD), "Control"
  // and "Default" groups. In practice, the groups would be e.g. 1% Enabled, 1%
  // Control, 98% Default, but here `selected_group` gets all the weight so that
  // the client deterministically falls into it.
  auto create_seed = [](const std::string& selected_group) {
    VariationsSeed seed;
    Study* study = seed.add_study();
    study->set_name("MyStudy");
    study->set_default_experiment_name("Default");
    study->set_runtime_mutable(true);
    study->set_activation_type(Study::ACTIVATE_ON_QUERY);
    study->set_consistency(Study::PERMANENT);
    Study::Experiment* enabled = study->add_experiment();
    enabled->set_name("Enabled");
    enabled->mutable_feature_association()->add_disable_feature(
        kTestRuntimeFeatureB.name);
    enabled->mutable_feature_association()->add_enable_feature(
        kTestRuntimeFeatureD.name);
    Study::Experiment* control = study->add_experiment();
    control->set_name("Control");
    Study::Experiment* default_group = study->add_experiment();
    default_group->set_name("Default");
    for (Study::Experiment& experiment : *study->mutable_experiment()) {
      experiment.set_probability_weight(
          experiment.name() == selected_group ? 100 : 0);
    }
    return seed;
  };

  {
    // 1. The study is applied at runtime and the client falls into "Default".
    base::HistogramTester histogram_tester;
    service.SimulateAndApplyRuntimeMutableChanges(create_seed("Default"));
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);

    const auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override_info != nullptr);
    EXPECT_EQ(override_info->group_name(), "Default");
    EXPECT_EQ(override_info->overridden_trial(), nullptr);
    EXPECT_FALSE(override_info->is_active());

    // Querying kTestRuntimeFeatureB should return its default state (true) and
    // activate the "Default" runtime override.
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_TRUE(override_info->is_active());
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
  }

  {
    // 2. The study is ramped up and the client moves from "Default" to
    // "Enabled". Because "Default" was associated with kTestRuntimeFeatureB and
    // kTestRuntimeFeatureD in FeatureList, this should succeed (rather than
    // fail with e.g. `kTrialNameCollision`).
    base::HistogramTester histogram_tester;
    service.SimulateAndApplyRuntimeMutableChanges(create_seed("Enabled"));
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);

    const auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override_info != nullptr);
    EXPECT_EQ(override_info->group_name(), "Enabled");
    EXPECT_EQ(override_info->overridden_trial(), nullptr);
    EXPECT_FALSE(override_info->is_active());

    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
    EXPECT_TRUE(override_info->is_active());
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  }
}

// Verifies that a client in a startup group that overrides the study's features
// can be moved to a "Default" group at runtime, in which case the features use
// their default states.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_StartupGroupToDefaultGroup) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureD,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());

  // Start with a static FieldTrial that disables kTestRuntimeFeatureB
  // (ENABLED_BY_DEFAULT) and enables kTestRuntimeFeatureD
  // (DISABLED_BY_DEFAULT).
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("MyStudy", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureB.name, base::FeatureList::OVERRIDE_DISABLE_FEATURE,
      trial);
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureD.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("MyStudy"));

  // Apply an ACTIVATE_ON_QUERY runtime seed that places the client into a
  // "Default" group (no feature_association), while "Group1" (weight 0)
  // references kTestRuntimeFeatureB and kTestRuntimeFeatureD.
  base::HistogramTester histogram_tester;
  VariationsSeed seed =
      CreateTestRuntimeMutableSeed("MyStudy", "Default", {}, {});
  Study* study = seed.mutable_study(0);
  study->set_activation_type(Study::ACTIVATE_ON_QUERY);
  Study::Experiment* other_exp = study->add_experiment();
  other_exp->set_name("Group1");
  other_exp->set_probability_weight(0);
  other_exp->mutable_feature_association()->add_disable_feature(
      kTestRuntimeFeatureB.name);
  other_exp->mutable_feature_association()->add_enable_feature(
      kTestRuntimeFeatureD.name);

  service.SimulateAndApplyRuntimeMutableChanges(seed);
  histogram_tester.ExpectUniqueSample(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kSuccess, 1);

  const auto* override_info =
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          "MyStudy");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->group_name(), "Default");
  EXPECT_EQ(override_info->overridden_trial(), trial);
  EXPECT_FALSE(override_info->is_active());

  // Querying kTestRuntimeFeatureD should return its default state (false,
  // overriding the static trial's OVERRIDE_ENABLE_FEATURE) and activate the
  // "Default" runtime override.
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureD));
  EXPECT_TRUE(override_info->is_active());
  // kTestRuntimeFeatureB should also use its default state (true), overriding
  // the static trial's OVERRIDE_DISABLE_FEATURE.
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
}

// Verifies that when a client starts in the "Default" group of an
// `ACTIVATE_ON_STARTUP` study created via `VariationsSeedProcessor`, the
// study's features are still associated with the startup trial so a subsequent
// runtime-mutable update (e.g. "Default" -> "Disabled") can override it without
// failing with `kTrialNameCollision`.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_StartupDefaultGroupToDisabled) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());

  // Create the startup trial from a seed via VariationsSeedProcessor in the
  // "Default" group (no feature_association), while "Disabled" (weight 0)
  // disables kTestRuntimeFeatureB.
  VariationsSeed startup_seed =
      CreateTestRuntimeMutableSeed("MyStudy", "Default", {}, {});
  Study* startup_study = startup_seed.mutable_study(0);
  startup_study->set_activation_type(Study::ACTIVATE_ON_STARTUP);
  Study::Experiment* disabled_exp = startup_study->add_experiment();
  disabled_exp->set_name("Disabled");
  disabled_exp->set_probability_weight(0);
  disabled_exp->mutable_feature_association()->add_disable_feature(
      kTestRuntimeFeatureB.name);

  StickyActivationManager sticky_activation_manager(/*local_state=*/nullptr);
  ClientFilterableState client_state(
      base::BindOnce([] { return false; }),
      base::BindOnce([] { return base::flat_set<uint64_t>(); }),
      base::BindOnce([] { return base::flat_set<std::string>(); }));
  client_state.version = version_info::GetVersion();
  EntropyProviders entropy_providers("client_id", {0, 8000}, "");
  VariationsLayers layers(startup_seed, entropy_providers);
  VariationsSeedProcessor(sticky_activation_manager)
      .CreateTrialsFromSeed(startup_seed, client_state, entropy_providers,
                            layers, feature_list.get());

  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::FieldTrial* startup_trial = base::FieldTrialList::Find("MyStudy");
  ASSERT_TRUE(startup_trial != nullptr);
  EXPECT_EQ(startup_trial->GetGroupNameWithoutActivation(), "Default");
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("MyStudy"));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));

  // Now apply a runtime-mutable seed that moves the client from "Default" to
  // "Disabled".
  base::HistogramTester histogram_tester;
  VariationsSeed runtime_seed = CreateTestRuntimeMutableSeed(
      "MyStudy", "Disabled", {}, {kTestRuntimeFeatureB.name});
  Study* runtime_study = runtime_seed.mutable_study(0);
  runtime_study->set_activation_type(Study::ACTIVATE_ON_STARTUP);
  Study::Experiment* default_exp = runtime_study->add_experiment();
  default_exp->set_name("Default");
  default_exp->set_probability_weight(0);

  service.SimulateAndApplyRuntimeMutableChanges(runtime_seed);
  histogram_tester.ExpectUniqueSample(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kSuccess, 1);

  const auto* override_info =
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          "MyStudy");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->group_name(), "Disabled");
  EXPECT_EQ(override_info->overridden_trial(), startup_trial);
  EXPECT_TRUE(override_info->is_active());
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
}

// Verifies that only session consistency studies cannot be applied.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NotPermanentConsistency) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    seed.mutable_study(0)->set_consistency(Study::SESSION);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kNotPermanentConsistency, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that low anonymity studies (e.g. filtered by Google group) cannot be
// applied.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_LowAnonymityStudy) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Make the client a member of Google group 123, so that the study below is
  // not filtered out.
  base::DictValue google_groups;
  google_groups.Set("Profile 1", base::ListValue().Append("123"));
  prefs_.SetDict(prefs::kVariationsGoogleGroups, std::move(google_groups));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    Study::Filter* filter = seed.mutable_study(0)->mutable_filter();
    filter->add_platform(ClientFilterableState::GetCurrentPlatform());
    filter->add_google_group(123);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kLowAnonymityStudy, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies the following scenario:
// - Initially, kTestRuntimeFeatureA is disabled by Killswitch/Disabled50.
// - A killswitch config "Killswitch/Disabled50" is received to killswitch the
//   feature -- it should not apply because that config was already applied.
// - A killswitch config "Killswitch/Disabled100" is received to killswitch the
//   feature -- it should apply successfully.
// - A killswitch config "Killswitch/Disabled100" is received to killswitch the
//   feature -- it should not apply because that config was already applied.
// - A killswitch config "Killswitch/Disabled50" is received to killswitch the
//   feature -- it should apply successfully (despite the original trial being
//   also "Killswitch/Disabled50").
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_AlreadyApplied) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Killswitch", "Disabled50");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_DISABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // Try applying Killswitch/Disabled50 -- should not apply because it was
    // already applied.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled50", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kAlreadyApplied, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch"));
  }

  {
    // Try applying Killswitch/Disabled100 -- should apply successfully (even
    // though the feature is already disabled).
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled100", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled100");
    EXPECT_EQ(override->overridden_trial(), trial);
  }

  {
    // Try applying Killswitch/Disabled100 again -- should not apply because it
    // was already applied.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled100", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kAlreadyApplied, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    // Override should be unchanged.
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled100");
    EXPECT_EQ(override->overridden_trial(), trial);
  }

  {
    // Try applying Killswitch/Disabled50 -- should apply successfully (even
    // though the feature is already disabled). Note also that the original
    // trial was also Killswitch/Disabled50, but it was overridden, so it is not
    // considered "currently applied" anymore.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled50", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled50");
    EXPECT_EQ(override->overridden_trial(), trial);
  }
}

// Verifies that runtime experiments with Google web experiment IDs are not
// applied.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_RuntimeExperimentHasGoogleWebId) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    seed.mutable_study(0)->mutable_experiment(0)->set_google_web_experiment_id(
        12345);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kRuntimeExperimentHasGoogleWebId,
        1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    seed.mutable_study(0)
        ->mutable_experiment(0)
        ->set_google_web_trigger_experiment_id(12345);
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kRuntimeExperimentHasGoogleWebId,
        1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that runtime experiments with params are applied when disabling
// features. The params are saved, but FeatureParam::Get() returns the default
// value while the feature is disabled.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_RuntimeExperimentHasParams) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed seed = CreateTestRuntimeMutableSeed(
      "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
  Study::Experiment::Param* param =
      seed.mutable_study(0)->mutable_experiment(0)->add_param();
  param->set_name(kTestRuntimeFeatureAParam.name);
  param->set_value("param_value");
  Study::Experiment::Param* enum_param =
      seed.mutable_study(0)->mutable_experiment(0)->add_param();
  enum_param->set_name(kTestRuntimeFeatureAEnumParam.name);
  enum_param->set_value("value_1");
  service.SimulateAndApplyRuntimeMutableChanges(seed);
  histogram_tester.ExpectUniqueSample(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kSuccess, 1);
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_EQ("default_value", kTestRuntimeFeatureAParam.Get());
  EXPECT_EQ(TestRuntimeEnum::kValue0, kTestRuntimeFeatureAEnumParam.Get());
  auto* override_info =
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          "MyStudy");
  ASSERT_TRUE(override_info);
  EXPECT_EQ(override_info->params().size(), 2u);
  EXPECT_EQ(override_info->params().at(kTestRuntimeFeatureAParam.name),
            "param_value");
  EXPECT_EQ(override_info->params().at(kTestRuntimeFeatureAEnumParam.name),
            "value_1");
}

// Verifies that the params of runtime experiments that enable features are
// saved and reflected in FeatureParam::Get() across successive runtime
// mutations.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_EnableWithParams) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_EQ("default_value", kTestRuntimeFeatureAParam.Get());
  EXPECT_EQ(TestRuntimeEnum::kValue0, kTestRuntimeFeatureAEnumParam.Get());

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {kTestRuntimeFeatureA.name}, {});
    Study::Experiment::Param* param =
        seed.mutable_study(0)->mutable_experiment(0)->add_param();
    param->set_name(kTestRuntimeFeatureAParam.name);
    param->set_value("param_value_1");
    Study::Experiment::Param* enum_param =
        seed.mutable_study(0)->mutable_experiment(0)->add_param();
    enum_param->set_name(kTestRuntimeFeatureAEnumParam.name);
    enum_param->set_value("value_1");
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_EQ("param_value_1", kTestRuntimeFeatureAParam.Get());
    EXPECT_EQ(TestRuntimeEnum::kValue1, kTestRuntimeFeatureAEnumParam.Get());
    EXPECT_EQ("param_value_1",
              base::GetFieldTrialParamValueByFeature(
                  kTestRuntimeFeatureA, kTestRuntimeFeatureAParam.name));
    EXPECT_EQ("value_1",
              base::GetFieldTrialParamValueByFeature(
                  kTestRuntimeFeatureA, kTestRuntimeFeatureAEnumParam.name));
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "Group1");
    EXPECT_EQ(override_info->params().size(), 2u);
    EXPECT_EQ(override_info->params().at(kTestRuntimeFeatureAParam.name),
              "param_value_1");
    EXPECT_EQ(override_info->params().at(kTestRuntimeFeatureAEnumParam.name),
              "value_1");
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group2", {kTestRuntimeFeatureA.name}, {});
    Study::Experiment::Param* param =
        seed.mutable_study(0)->mutable_experiment(0)->add_param();
    param->set_name(kTestRuntimeFeatureAParam.name);
    param->set_value("param_value_2");
    Study::Experiment::Param* enum_param =
        seed.mutable_study(0)->mutable_experiment(0)->add_param();
    enum_param->set_name(kTestRuntimeFeatureAEnumParam.name);
    enum_param->set_value("value_2");
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_EQ("param_value_2", kTestRuntimeFeatureAParam.Get());
    EXPECT_EQ(TestRuntimeEnum::kValue2, kTestRuntimeFeatureAEnumParam.Get());
    EXPECT_EQ("param_value_2",
              base::GetFieldTrialParamValueByFeature(
                  kTestRuntimeFeatureA, kTestRuntimeFeatureAParam.name));
    EXPECT_EQ("value_2",
              base::GetFieldTrialParamValueByFeature(
                  kTestRuntimeFeatureA, kTestRuntimeFeatureAEnumParam.name));
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "Group2");
    EXPECT_EQ(override_info->params().size(), 2u);
    EXPECT_EQ(override_info->params().at(kTestRuntimeFeatureAParam.name),
              "param_value_2");
    EXPECT_EQ(override_info->params().at(kTestRuntimeFeatureAEnumParam.name),
              "value_2");
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group3", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_EQ("default_value", kTestRuntimeFeatureAParam.Get());
    EXPECT_EQ(TestRuntimeEnum::kValue0, kTestRuntimeFeatureAEnumParam.Get());
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "Group3");
    EXPECT_EQ(override_info->params().size(), 0u);
  }
}

// Verifies that overriding a trial with Google web experiment IDs is not
// allowed (even if the variation ID was set on an unselected group in that
// trial).
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_OverriddenTrialHasGoogleWebId) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("MyTrial", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Associate a Google web VariationID with an unselected group in "MyTrial".
  AssociateGoogleVariationIDForTesting(GOOGLE_WEB_PROPERTIES_ANY_CONTEXT,
                                       "MyTrial", "UnselectedGroup", 12345);

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kOverriddenTrialHasGoogleWebId, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that experiments that specify the same feature in both
// enable_feature and disable_feature are rejected.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_FeatureBothEnabledAndDisabled) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed seed = CreateTestRuntimeMutableSeed(
      "MyStudy", "Group1", {kTestRuntimeFeatureA.name},
      {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(seed);
  histogram_tester.ExpectUniqueSample(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kFeatureBothEnabledAndDisabled, 1);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_FALSE(
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          "MyStudy"));
}

// Verifies that non-runtime mutable features should not work.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NonRuntimeMutableFeature) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {},
        {kTestRuntimeFeatureA.name, kTestRegularFeature.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kNonRuntimeMutableFeature, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRegularFeature));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that if a feature was overridden by a command line flag, runtime
// mutable configs won't be applied.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_FeatureOverriddenFromCommandLine) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->InitFromCommandLine(kTestRuntimeFeatureB.name, "");
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "MyStudy", "Group1", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeatureOverriddenFromCommandLine,
        1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "MyStudy"));
  }
}

// Verifies that if a controlling trial was manually overridden at startup (e.g.
// via chrome://metrics-internals/#field-trials or --force-fieldtrials), runtime
// mutable configs won't override it.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ControllingTrialIsOverridden) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureC,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->InitFromCommandLine(
      std::string(kTestRuntimeFeatureB.name) + ":param/val", "");

  ASSERT_TRUE(base::FieldTrialList::CreateTrialsFromString(
      "OverriddenFeatureTrial/ForcedGroup/OverriddenNoOpTrial/ForcedGroup/",
      base::FieldTrial::OverrideType::kMetricsInternals));
  ASSERT_TRUE(base::FieldTrialList::CreateTrialsFromString(
      "CommandLineNoOpTrial/ForcedGroup/",
      base::FieldTrial::OverrideType::kCommandLine));
  base::FieldTrial* feature_trial =
      base::FieldTrialList::Find("OverriddenFeatureTrial");
  ASSERT_TRUE(feature_trial);
  ASSERT_TRUE(feature_trial->IsOverridden());
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      feature_trial);
  base::FieldTrial* noop_trial =
      base::FieldTrialList::Find("OverriddenNoOpTrial");
  ASSERT_TRUE(noop_trial);
  ASSERT_TRUE(noop_trial->IsOverridden());
  base::FieldTrial* cmdline_noop_trial =
      base::FieldTrialList::Find("CommandLineNoOpTrial");
  ASSERT_TRUE(cmdline_noop_trial);
  ASSERT_TRUE(cmdline_noop_trial->IsOverridden());
  base::FieldTrial* about_flags_trial = base::FieldTrialList::CreateFieldTrial(
      "AboutFlagsTrial", "ForcedGroup", /*is_low_anonymity=*/false,
      base::FieldTrial::OverrideType::kAboutFlags);
  ASSERT_TRUE(about_flags_trial);
  ASSERT_TRUE(about_flags_trial->IsOverridden());
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureC.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      about_flags_trial);

  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Case 1: Feature-bearing runtime study with the same name as the overridden
  // controlling trial.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "OverriddenFeatureTrial", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialIsOverridden, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "OverriddenFeatureTrial"));
  }

  // Case 2: Feature-bearing runtime study with a different name (e.g. a
  // killswitch study) targeting the same overridden controlling trial.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchStudy", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialIsOverridden, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchStudy"));
  }

  // Case 3: Feature-less (no-op) runtime study targeting a metrics-internals
  // overridden no-op startup trial.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed =
        CreateTestRuntimeMutableSeed("OverriddenNoOpTrial", "NewGroup", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialIsOverridden, 1);
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "OverriddenNoOpTrial"));
  }

  // Case 4: Feature-less (no-op) runtime study targeting a command-line
  // overridden (--force-fieldtrials) no-op startup trial.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed("CommandLineNoOpTrial",
                                                       "NewGroup", {}, {});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialIsOverridden, 1);
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "CommandLineNoOpTrial"));
  }

  // Case 5: Feature-bearing runtime study targeting a feature overridden via
  // `--enable-features=Feature:k/v` (whose backing synthetic trial is tagged
  // `kCommandLine` by `FeatureList::InitFromCommandLine()`).
  {
    EXPECT_FALSE(
        base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
            kTestRuntimeFeatureB.name));
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "ParamOverrideStudy", "Disabled", {}, {kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialIsOverridden, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_EQ("val", base::GetFieldTrialParamValueByFeature(
                         kTestRuntimeFeatureB, "param"));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "ParamOverrideStudy"));
  }

  // Case 6: Feature-bearing runtime study targeting a feature controlled by an
  // `about://flags` param trial (`OverrideType::kAboutFlags`), which relies on
  // `trial_to_override->IsOverridden()`.
  {
    EXPECT_FALSE(
        base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
            kTestRuntimeFeatureC.name));
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "AboutFlagsStudy", "Disabled", {}, {kTestRuntimeFeatureC.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialIsOverridden, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureC));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "AboutFlagsStudy"));
  }
}

// Verifies the following scenario:
// 1. kTestRuntimeFeatureA is enabled by Trial1, kTestRuntimeFeatureB is enabled
//    by Trial2.
// 2. A killswitch config is received to killswitch both features -- it should
//    not apply because they are controlled by different trials.
// 3. A killswitch config is received to killswitch only kTestRuntimeFeatureA --
//    it should apply successfully.
// 4. A killswitch config is received to killswitch both features -- it should
//    not apply because they are controlled by different trials.
// 5. A killswitch config is received to killswitch only kTestRuntimeFeatureB --
//    it should apply successfully.
// 6. A killswitch config is received to killswitch both features -- it should
//    not apply because they are controlled by different trials.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_FeaturesControlledByDifferentTrials) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial1 =
      base::FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  base::FieldTrial* trial2 =
      base::FieldTrialList::CreateFieldTrial("Trial2", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial1);
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureB.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial2);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeaturesNotControlledBySameTrial,
        1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB"));
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchA", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchA");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled");
    EXPECT_EQ(override->overridden_trial(), trial1);
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeaturesNotControlledBySameTrial,
        1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB"));
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchB", "Disabled", {}, {kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled");
    EXPECT_EQ(override->overridden_trial(), trial2);
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeaturesNotControlledBySameTrial,
        1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB"));
  }
}

// Verifies the following scenario:
// 1. kTestRuntimeFeatureA is enabled by Trial1, kTestRuntimeFeatureB is not
//    enabled by any trial (but it is ENABLED_BY_DEFAULT).
// 2. A killswitch config is received to killswitch both features -- it should
//    not apply because they are controlled by different trials.
// 3. A killswitch config is received to killswitch only kTestRuntimeFeatureA --
//    it should apply successfully.
// 4. A killswitch config is received to killswitch both features -- it should
//    not apply because they are controlled by different trials.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_OneFeatureControlledByTrial) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeaturesNotControlledBySameTrial,
        1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB"));
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchA", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchA");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled");
    EXPECT_EQ(override->overridden_trial(), trial);
  }

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);

    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeaturesNotControlledBySameTrial,
        1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB"));
  }
}

// Verifies that if a killswitch config killswitches FeatureA, but the trial
// controlling FeatureA also controls other features, then the killswitch is not
// applied.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ControllingTrialHasOtherFeatures) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial);
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureB.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // Killswitch only A -- should not apply since the trial for A ("Trial1")
    // also controls B.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchA", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialHasOtherFeatures,
        1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchA"));
  }

  {
    // Killswitch both A and B -- should apply.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled", {},
        {kTestRuntimeFeatureB.name, kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled");
    EXPECT_EQ(override->overridden_trial(), trial);
  }

  {
    // Try kill switching only A again -- should not apply since the override
    // trial for A ("KillswitchAAndB") also controls B.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchA", "Disable", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialHasOtherFeatures,
        1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchA"));
    // Previous override is still active.
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled");
    EXPECT_EQ(override->overridden_trial(), trial);
  }
}

// Verifies that checking associated features for a controlling trial does not
// crash when FeatureList overrides contains features with null field trials
// (e.g., features overridden from command line or via extra feature overrides).
// This was a previously buggy behaviour.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NullFieldTrialInOverrides) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  // Register an extra feature override without an associated FieldTrial
  // (`field_trial` pointer inside `overrides_` will be null).
  feature_list->RegisterExtraFeatureOverrides(
      {{kTestRegularFeature, base::FeatureList::OVERRIDE_DISABLE_FEATURE}});
  // Enable runtime mutability for `kTestRuntimeFeatureA` controlled by
  // "Trial1".
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchA", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    auto* override_info =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchA");
    ASSERT_TRUE(override_info);
    EXPECT_EQ(override_info->group_name(), "Disabled");
    EXPECT_EQ(override_info->overridden_trial(), trial);
  }
}

// Verifies that if a killswitch config disables features that are all not
// associated with any trial, then the killswitch can be applied. However, from
// then on, only configs that disable the same set of features will be applied.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_FeaturesWithNoTrials) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureC,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // Killswitch A and B -- should apply since they are both not controlled by
    // any trial.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled50", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureC));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled50");
    EXPECT_EQ(override->overridden_trial(), nullptr);
  }

  {
    // Killswitch A, B, and C. Had this been the first killswitch config
    // received, it would have been applied. But since the previous config
    // (killswitch A and B) was already applied, this killswitch is rejected
    // as not all features are controlled by the same trial (A and B are
    // controlled by KillswitchAAndB, but C is not).
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchABC", "Disabled", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name,
         kTestRuntimeFeatureC.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kFeaturesNotControlledBySameTrial,
        1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureC));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchABC"));
    // Previous override is still active.
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled50");
    EXPECT_EQ(override->overridden_trial(), nullptr);
  }

  {
    // Killswitch only A. Again, had this been the first killswitch config
    // received, it would have been applied. But since the previous config
    // (killswitch A and B) was already applied, this killswitch is rejected
    // as the controlling override trial (KillswitchAAndB) also controls
    // FeatureB.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchA", "DisableA", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kControllingTrialHasOtherFeatures,
        1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureC));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchA"));
    // Previous override is still active.
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled50");
    EXPECT_EQ(override->overridden_trial(), nullptr);
  }

  {
    // A new killswitch config is received that only disables features A and B.
    // This should be applied successfully as it's the same set of features.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "KillswitchAAndB", "Disabled100", {},
        {kTestRuntimeFeatureA.name, kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureC));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "KillswitchAAndB");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled100");
    EXPECT_EQ(override->overridden_trial(), nullptr);
  }
}

// Verifies that a killswitch config that would result in a trial name collision
// (either with an existing FieldTrial or a runtime mutable trial) is not
// applied. However, if that colliding trial is about to be overridden by the
// killswitch, then the killswitch can be applied.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_TrialNameCollision) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  base::FieldTrial* trial1 =
      base::FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureA.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial1);
  base::FieldTrial* trial2 =
      base::FieldTrialList::CreateFieldTrial("Trial2", "Group2");
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeFeatureB.name, base::FeatureList::OVERRIDE_ENABLE_FEATURE,
      trial2);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    // Killswitch FeatureA with a runtime override name "Trial2". This should
    // fail since there already exists a separate "Trial2" (which controls
    // FeatureB).
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Trial2", "Group3", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kTrialNameCollision, 1);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Trial2"));
  }

  {
    // Killswitch FeatureA with a runtime override name "Trial1". Although there
    // already exists a "Trial1" (which controls FeatureA), the killswitch is
    // still applied as it is overriding that exact trial and hence does not
    // introduce a name collision.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Trial1", "Group3", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Trial1");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Group3");
    EXPECT_EQ(override->overridden_trial(), trial1);
  }

  {
    // Killswitch FeatureA with a runtime override name "Killswitch". This
    // should apply as there are no trials at all with the name "Killswitch".
    // It should also replace the "Trial1" override.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled50", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Trial1"));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled50");
    EXPECT_EQ(override->overridden_trial(), trial1);
  }

  {
    // Killswitch FeatureB with a runtime override name "Killswitch". This
    // should not apply as there already exists a runtime override with the
    // name "Killswitch" (which controls FeatureA).
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "DisableB", {}, {kTestRuntimeFeatureB.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kTrialNameCollision, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    // The previously existing override should be unchanged.
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled50");
    EXPECT_EQ(override->overridden_trial(), trial1);
  }

  {
    // Killswitch FeatureA with a runtime override name "Killswitch". Although
    // there already exists a "Killswitch" (which controls FeatureA), the
    // killswitch is still applied as it is overriding that exact override and
    // hence does not introduce a name collision.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Killswitch", "Disabled100", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled100");
    EXPECT_EQ(override->overridden_trial(), trial1);
  }

  {
    // Finally, killswitch FeatureA with a runtime override name "Trial1", which
    // is the original name of the trial that disabled FeatureA. For the same
    // reasons as earlier, this should be applied successfully. It should also
    // replace the "Killswitch" override.
    base::HistogramTester histogram_tester;
    VariationsSeed seed = CreateTestRuntimeMutableSeed(
        "Trial1", "Disabled", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(seed);
    histogram_tester.ExpectUniqueSample(
        kPrepareRuntimeMutableChangesResultMetric,
        PrepareRuntimeMutableChangesResult::kSuccess, 1);
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
    EXPECT_FALSE(
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Killswitch"));
    auto* override =
        base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
            "Trial1");
    ASSERT_TRUE(override);
    EXPECT_EQ(override->group_name(), "Disabled");
    EXPECT_EQ(override->overridden_trial(), trial1);
  }
}

// Verifies that the "SeedRolloutRuntimeMutable" study is processed first during
// SimulateAndApplyRuntimeMutableChanges.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_RuntimeMonitoringStudyProcessedFirst) {
  EXPECT_STREQ(kRuntimeMonitoringStudyName, "SeedRolloutRuntimeMutable");

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureC,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  class TestObserver : public base::RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const base::RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      applied_order.push_back(override_info.trial_name());
    }
    std::vector<std::string> applied_order;
  };

  TestObserver observer;
  base::RuntimeFieldTrialOverrides::GetInstance()->AddObserver(&observer);

  base::HistogramTester histogram_tester;
  VariationsSeed seed;
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study1", "Group1", {},
                                                    {kTestRuntimeFeatureA.name})
                           .mutable_study(0);
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study2", "Group2", {},
                                                    {kTestRuntimeFeatureB.name})
                           .mutable_study(0);
  *seed.add_study() = *CreateTestRuntimeMutableSeed(kRuntimeMonitoringStudyName,
                                                    "GroupRollout", {}, {})
                           .mutable_study(0);
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study3", "Group3", {},
                                                    {kTestRuntimeFeatureC.name})
                           .mutable_study(0);

  service.SimulateAndApplyRuntimeMutableChanges(seed);

  // The `kRuntimeMonitoringStudyName` study should have been applied first,
  // and the other studies should have been applied in their original relative
  // order.
  EXPECT_THAT(observer.applied_order,
              testing::ElementsAre(kRuntimeMonitoringStudyName, "Study1",
                                   "Study2", "Study3"));

  auto* rollout_override =
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          kRuntimeMonitoringStudyName);
  ASSERT_TRUE(rollout_override);
  EXPECT_EQ(rollout_override->group_name(), "GroupRollout");
  EXPECT_EQ(rollout_override->overridden_trial(), nullptr);

  base::RuntimeFieldTrialOverrides::GetInstance()->RemoveObserver(&observer);
}

// Verifies that `base::RuntimeFieldTrialOverrides::Observer`s, which are
// notified synchronously from within the mutation phase, observe the *new*
// feature state (i.e. the feature states are updated before the field trial
// override is applied).
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ObserverSeesUpdatedFeatureState) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  ASSERT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));

  class TestObserver : public base::RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const base::RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      notified = true;
      feature_enabled = base::FeatureList::IsEnabled(kTestRuntimeFeatureA);
      auto override_info_opt =
          base::FeatureList::GetInstance()
              ->GetAssociatedRuntimeFieldTrialOverrideInfoByFeatureName(
                  kTestRuntimeFeatureA.name);
      CHECK(override_info_opt.has_value())
          << kTestRuntimeFeatureA.name
          << " is not registered as runtime-mutable.";
      CHECK(override_info_opt.value())
          << "Observers must not be notified before the runtime override for "
          << kTestRuntimeFeatureA.name << " has been applied.";
      associated_trial_name = override_info_opt.value()->trial_name();
    }

    bool notified = false;
    // The state observed from within `OnRuntimeFieldTrialOverride()`.
    bool feature_enabled = true;
    std::string associated_trial_name;
  };

  TestObserver observer;
  base::RuntimeFieldTrialOverrides::GetInstance()->AddObserver(&observer);

  VariationsSeed seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(seed);

  EXPECT_TRUE(observer.notified);
  // The feature state must already reflect the killswitch when the observer is
  // notified.
  EXPECT_FALSE(observer.feature_enabled);
  EXPECT_EQ(observer.associated_trial_name, "Study1");
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));

  base::RuntimeFieldTrialOverrides::GetInstance()->RemoveObserver(&observer);
}

// Verifies that across multiple studies, all pre-mutation callbacks are run
// before any mutations (FieldTrial override and feature state update), and all
// mutations are applied before any post-mutation callbacks are run.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_CallbackOrderAcrossMultipleStudies) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  std::vector<std::string> event_log;

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log](std::reference_wrapper<const base::Feature> feature,
                       std::string_view study_name, std::string_view group_name,
                       bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("A_pre");
            EXPECT_EQ(study_name, "Study1");
            EXPECT_EQ(group_name, "Group1");
            EXPECT_TRUE(old_is_enabled);
            EXPECT_FALSE(new_is_enabled);
            // Neither feature should have been mutated yet.
            EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
            EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
            EXPECT_FALSE(base::RuntimeFieldTrialOverrides::GetInstance()
                             ->GetRuntimeOverride("Study1"));
            EXPECT_FALSE(base::RuntimeFieldTrialOverrides::GetInstance()
                             ->GetRuntimeOverride("Study2"));
          }),
      /*post_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log](std::reference_wrapper<const base::Feature> feature,
                       std::string_view study_name, std::string_view group_name,
                       bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("A_post");
            EXPECT_EQ(study_name, "Study1");
            EXPECT_EQ(group_name, "Group1");
            EXPECT_TRUE(old_is_enabled);
            EXPECT_FALSE(new_is_enabled);
            // All mutations should have been applied already.
            EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
            EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
            EXPECT_TRUE(base::RuntimeFieldTrialOverrides::GetInstance()
                            ->GetRuntimeOverride("Study1"));
            EXPECT_TRUE(base::RuntimeFieldTrialOverrides::GetInstance()
                            ->GetRuntimeOverride("Study2"));
          }));
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log](std::reference_wrapper<const base::Feature> feature,
                       std::string_view study_name, std::string_view group_name,
                       bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("B_pre");
            EXPECT_EQ(study_name, "Study2");
            EXPECT_EQ(group_name, "Group2");
            EXPECT_TRUE(old_is_enabled);
            EXPECT_FALSE(new_is_enabled);
            // Neither feature should have been mutated yet.
            EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
            EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
            EXPECT_FALSE(base::RuntimeFieldTrialOverrides::GetInstance()
                             ->GetRuntimeOverride("Study1"));
            EXPECT_FALSE(base::RuntimeFieldTrialOverrides::GetInstance()
                             ->GetRuntimeOverride("Study2"));
          }),
      /*post_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log](std::reference_wrapper<const base::Feature> feature,
                       std::string_view study_name, std::string_view group_name,
                       bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("B_post");
            EXPECT_EQ(study_name, "Study2");
            EXPECT_EQ(group_name, "Group2");
            EXPECT_TRUE(old_is_enabled);
            EXPECT_FALSE(new_is_enabled);
            // All mutations should have been applied already.
            EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
            EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
            EXPECT_TRUE(base::RuntimeFieldTrialOverrides::GetInstance()
                            ->GetRuntimeOverride("Study1"));
            EXPECT_TRUE(base::RuntimeFieldTrialOverrides::GetInstance()
                            ->GetRuntimeOverride("Study2"));
          }));
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed seed;
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study1", "Group1", {},
                                                    {kTestRuntimeFeatureA.name})
                           .mutable_study(0);
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study2", "Group2", {},
                                                    {kTestRuntimeFeatureB.name})
                           .mutable_study(0);

  service.SimulateAndApplyRuntimeMutableChanges(seed);

  EXPECT_THAT(event_log,
              testing::ElementsAre("A_pre", "B_pre", "A_post", "B_post"));
  histogram_tester.ExpectBucketCount(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kSuccess, 2);
  histogram_tester.ExpectTotalCount(
      kApplyRuntimeMutableChangesValidationFailedStudyNameMetric, 0);
}

// Verifies that right before runtime mutable mutations are applied, the UMA log
// is rotated (closed and reopened) via the client. Also verifies that it is not
// rotated if there are no prepared changes or conflicting changes.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_RotatesUmaLog) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  std::vector<std::string> event_log;

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log, &service](
              std::reference_wrapper<const base::Feature> feature,
              std::string_view study_name, std::string_view group_name,
              bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("pre_mutation");
            // Before mutations are applied, RotateUmaLogForRuntimeMutability
            // should not have been called yet.
            EXPECT_EQ(service.client()
                          ->rotate_uma_log_for_runtime_mutability_call_count(),
                      0);
            EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
          }),
      /*post_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log, &service](
              std::reference_wrapper<const base::Feature> feature,
              std::string_view study_name, std::string_view group_name,
              bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("post_mutation");
            // After mutations are applied, RotateUmaLogForRuntimeMutability
            // should have been called exactly once.
            EXPECT_EQ(service.client()
                          ->rotate_uma_log_for_runtime_mutability_call_count(),
                      1);
            EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
          }));
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Case 1: Empty prepared changes (e.g. no eligible studies in seed).
  // RotateUmaLogForRuntimeMutability should not be called.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed ineligible_seed = CreateTestRuntimeMutableSeed(
        "Study1", "Group1", {}, {kTestRegularFeature.name});
    service.SimulateAndApplyRuntimeMutableChanges(ineligible_seed);
    EXPECT_EQ(
        service.client()->rotate_uma_log_for_runtime_mutability_call_count(),
        0);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesTimeMetric, 1);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric, 0);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 0);
  }

  // Case 2: Conflicting changes. RotateUmaLogForRuntimeMutability should not be
  // called.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed conflicting_seed;
    *conflicting_seed.add_study() =
        *CreateTestRuntimeMutableSeed("Study1", "Group1", {},
                                      {kTestRuntimeFeatureA.name})
             .mutable_study(0);
    *conflicting_seed.add_study() =
        *CreateTestRuntimeMutableSeed("Study2", "Group2", {},
                                      {kTestRuntimeFeatureA.name})
             .mutable_study(0);
    service.SimulateAndApplyRuntimeMutableChanges(conflicting_seed);
    EXPECT_EQ(
        service.client()->rotate_uma_log_for_runtime_mutability_call_count(),
        0);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesTimeMetric, 1);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric, 0);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 0);
  }

  // Case 3: Valid changes. RotateUmaLogForRuntimeMutability should be called
  // exactly once, right after pre-mutation callbacks and right before
  // mutations are applied.
  {
    base::HistogramTester histogram_tester;
    VariationsSeed valid_seed = CreateTestRuntimeMutableSeed(
        "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
    service.SimulateAndApplyRuntimeMutableChanges(valid_seed);
    EXPECT_THAT(event_log,
                testing::ElementsAre("pre_mutation", "post_mutation"));
    EXPECT_EQ(
        service.client()->rotate_uma_log_for_runtime_mutability_call_count(),
        1);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesTimeMetric, 1);
    histogram_tester.ExpectUniqueSample(
        kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric,
        metrics::MetricsService::RotateUmaLogResult::kSuccess, 1);
    histogram_tester.ExpectTotalCount(
        kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 1);
  }
}

// Verifies that when the rotate_uma_log param is false,
// RotateUmaLogForRuntimeMutability is not called when applying mutations, and
// seed processing is not delayed even if ShouldDelayRuntimeMutability() returns
// true.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_RotateUmaLogDisabled) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.client()->set_should_delay_runtime_mutability(true);

  // `kFeatureParamWithCache` must be disabled for the `rotate_uma_log`
  // override to take effect: BASE_FEATURE_PARAM() caches the param value in a
  // process-wide static on first Get(), so this test would otherwise read the
  // default value cached by an earlier test in the same process.
  // `ScopedFeatureList` does not disable the cache automatically when
  // InitWithFeatureList() is used.
  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->InitFromCommandLine(
      /*enable_features=*/"VariationsRuntimeMutability:rotate_uma_log/false",
      /*disable_features=*/base::features::kFeatureParamWithCache.name);
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/base::DoNothing());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed valid_seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(valid_seed);

  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric, 0);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 0);
}

// Verifies that when RotateUmaLogForRuntimeMutability returns a non-success
// result, RotateUmaLogResult records that result and RotateUmaLogTime is not
// recorded.
TEST_F(VariationsServiceTest, ApplyRuntimeMutableChanges_RotateUmaLogFails) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.client()->set_rotate_uma_log_result(
      metrics::MetricsService::RotateUmaLogResult::kTooEarly);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/base::DoNothing());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed valid_seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(valid_seed);

  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 1);
  histogram_tester.ExpectUniqueSample(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric,
      metrics::MetricsService::RotateUmaLogResult::kTooEarly, 1);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 0);
}

// Verifies that when ShouldDelayRuntimeMutability() returns true, the runtime
// mutable seed is not processed immediately and is instead retried after 30
// seconds until ShouldDelayRuntimeMutability() returns false.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ShouldDelayRuntimeMutabilityRetries) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.client()->set_should_delay_runtime_mutability(true);

  std::vector<std::string> event_log;

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log](std::reference_wrapper<const base::Feature> feature,
                       std::string_view study_name, std::string_view group_name,
                       bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("pre_mutation");
          }),
      /*post_mutation_callback=*/
      base::BindLambdaForTesting(
          [&event_log](std::reference_wrapper<const base::Feature> feature,
                       std::string_view study_name, std::string_view group_name,
                       bool old_is_enabled, bool new_is_enabled) {
            event_log.push_back("post_mutation");
          }));
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed valid_seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(valid_seed);

  // Initial attempt should see ShouldDelayRuntimeMutability() == true and defer
  // processing without running callbacks or rotating the log.
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_TRUE(event_log.empty());
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesTimeMetric, 0);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric, 0);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 0);

  // Fast-forward 29 seconds: retry has not happened yet.
  task_environment_.FastForwardBy(base::Seconds(29));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);

  // Fast-forward 1 more second (total 30s): retry runs,
  // ShouldDelayRuntimeMutability() is still true, so it schedules another retry
  // in 30s without processing.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_TRUE(event_log.empty());
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesTimeMetric, 0);

  // Now allow the UMA log to be closed, and fast-forward 30 seconds.
  service.client()->set_should_delay_runtime_mutability(false);
  task_environment_.FastForwardBy(base::Seconds(30));

  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_THAT(event_log, testing::ElementsAre("pre_mutation", "post_mutation"));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 1);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesTimeMetric, 1);
  histogram_tester.ExpectUniqueSample(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric,
      metrics::MetricsService::RotateUmaLogResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogTimeMetric, 1);
}

// Verifies that if ShouldDelayRuntimeMutability() remains true past the maximum
// number of retries (4 retries = 2 minutes), the pending runtime mutable seed
// is applied anyway rather than being delayed indefinitely, and any subsequent
// seed in the same session is also applied immediately without retrying again.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ShouldDelayRuntimeMutabilityMaxRetries) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.client()->set_should_delay_runtime_mutability(true);
  service.client()->set_rotate_uma_log_result(
      metrics::MetricsService::RotateUmaLogResult::kTooEarly);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/base::DoNothing());
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/base::DoNothing());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed valid_seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(valid_seed);

  // Across the first 3 retries (at 30s, 60s, 90s), the seed should still be
  // delayed because ShouldDelayRuntimeMutability() remains true.
  for (int i = 0; i < 3; ++i) {
    task_environment_.FastForwardBy(base::Seconds(30));
    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
    EXPECT_EQ(
        service.client()->rotate_uma_log_for_runtime_mutability_call_count(),
        0);
  }

  // On the 4th retry (at 120s), the max retry limit is reached, so the seed
  // should be applied even though ShouldDelayRuntimeMutability() is still true.
  task_environment_.FastForwardBy(base::Seconds(30));
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 1);
  histogram_tester.ExpectUniqueSample(
      kSimulateAndApplyRuntimeMutableChangesRotateUmaLogResultMetric,
      metrics::MetricsService::RotateUmaLogResult::kTooEarly, 1);

  // Because the max retry count is a per-session cap, a subsequent seed should
  // be applied immediately without waiting for another 4 retries.
  VariationsSeed second_seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  *second_seed.add_study() =
      *CreateTestRuntimeMutableSeed("Study2", "Group2", {},
                                    {kTestRuntimeFeatureB.name})
           .mutable_study(0);
  service.SimulateAndApplyRuntimeMutableChanges(second_seed);
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 2);
}

// Verifies that if a seed is delayed because ShouldDelayRuntimeMutability()
// returns true, and a new seed arrives during the 30-second waiting period,
// the new seed supersedes the pending seed so that only the newer seed is
// applied and the UMA log is rotated only once.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NewSeedSupersedesPending) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.client()->set_should_delay_runtime_mutability(true);

  std::vector<std::string> applied_features;

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  auto record_post_mutation = base::BindLambdaForTesting(
      [&applied_features](std::reference_wrapper<const base::Feature> feature,
                          std::string_view study_name,
                          std::string_view group_name, bool old_is_enabled,
                          bool new_is_enabled) {
        applied_features.push_back(
            base::StrCat({feature.get().name, ":", group_name}));
      });
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/record_post_mutation);
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureB,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/record_post_mutation);
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Seed 1 disables kTestRuntimeFeatureA. Because
  // ShouldDelayRuntimeMutability() is true, it is delayed and scheduled to
  // retry in 30 seconds.
  VariationsSeed seed1 = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(seed1);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_TRUE(applied_features.empty());
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);

  // 10 seconds later, while ShouldDelayRuntimeMutability() is still true,
  // Seed 2 arrives (which only disables kTestRuntimeFeatureB, superseding
  // Seed 1). It stops Seed 1's timer and schedules a new 30-second retry for
  // Seed 2.
  task_environment_.FastForwardBy(base::Seconds(10));
  VariationsSeed seed2 = CreateTestRuntimeMutableSeed(
      "Study2", "Group2", {}, {kTestRuntimeFeatureB.name});
  service.SimulateAndApplyRuntimeMutableChanges(seed2);

  // 20 seconds later (at t = 30s, when Seed 1's timer would have fired),
  // nothing happens because Seed 1 was canceled and Seed 2's timer fires at
  // t = 40s.
  service.client()->set_should_delay_runtime_mutability(false);
  task_environment_.FastForwardBy(base::Seconds(20));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_TRUE(applied_features.empty());
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);

  // 10 seconds later (at t = 40s), Seed 2's timer fires. Only Seed 2 is
  // applied (kTestRuntimeFeatureA remains enabled), and the UMA log is rotated
  // only once.
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureB));
  EXPECT_THAT(applied_features, testing::ElementsAre(base::StrCat(
                                    {kTestRuntimeFeatureB.name, ":Group2"})));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 1);
}

// Verifies that if a seed is delayed because ShouldDelayRuntimeMutability()
// returns true, and a new seed with no runtime-mutable studies arrives during
// the waiting period, the new seed still cancels the pending seed.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_NonMutableSeedCancelsPending) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.client()->set_should_delay_runtime_mutability(true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/base::DoNothing(),
      /*post_mutation_callback=*/base::DoNothing());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Seed 1 disables kTestRuntimeFeatureA and is delayed for 30 seconds.
  VariationsSeed seed1 = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  service.SimulateAndApplyRuntimeMutableChanges(seed1);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));

  // 10 seconds later, Seed 2 arrives with no runtime-mutable studies. It should
  // cancel the pending Seed 1.
  task_environment_.FastForwardBy(base::Seconds(10));
  VariationsSeed seed2 = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});
  seed2.mutable_study(0)->set_runtime_mutable(false);
  service.SimulateAndApplyRuntimeMutableChanges(seed2);

  // Even after ShouldDelayRuntimeMutability() becomes false and 30 seconds
  // elapse, Seed 1 is never applied.
  service.client()->set_should_delay_runtime_mutability(false);
  task_environment_.FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_EQ(
      service.client()->rotate_uma_log_for_runtime_mutability_call_count(), 0);
}

// Verifies that if post-mutation validation fails, the study name hash is
// emitted to Variations.ApplyRuntimeMutableChanges.ValidationFailedStudyName.
//
// This test simulates a corrupted mutation by injecting a post-mutation
// callback that actively subverts the freshly-created RuntimeFieldTrialInfo's
// group_name. VariationsService iterates over the live overrides
// during its final validation pass, detects the mismatch between the expected
// "Group1" and the corrupted group name, and logs the telemetry failure.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_ValidationFailedTelemetry) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::BindLambdaForTesting(
          [](std::reference_wrapper<const base::Feature> feature,
             std::string_view study_name, std::string_view group_name,
             bool old_is_enabled, bool new_is_enabled) {
            // Tamper with the runtime override to simulate a corrupted state.
            auto override_info =
                base::FeatureList::GetInstance()
                    ->GetAssociatedRuntimeFieldTrialOverrideInfoByFeatureName(
                        feature.get().name);
            CHECK(override_info.has_value())
                << feature.get().name
                << " is not registered as runtime-mutable.";
            CHECK(override_info.value())
                << "Post-mutation callbacks must not run before the runtime "
                   "override for "
                << feature.get().name << " has been applied.";
            const_cast<std::string&>(override_info.value()->group_name()) =
                "CorruptedGroup";
          }));
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed seed = CreateTestRuntimeMutableSeed(
      "Study1", "Group1", {}, {kTestRuntimeFeatureA.name});

  service.SimulateAndApplyRuntimeMutableChanges(seed);

  histogram_tester.ExpectUniqueSample(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      kApplyRuntimeMutableChangesValidationFailedStudyNameMetric,
      static_cast<int>(variations::HashName("Study1")), 1);
}

// Verifies that if multiple studies in the same seed contain conflicting
// changes (e.g. overlapping features), the batch is rejected and
// Variations.ApplyRuntimeMutableChanges.HasConflictingChanges records true.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_HasConflictingChanges_OverlappingFeatures) {
  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);

  bool callback_called = false;
  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::BindLambdaForTesting(
          [&callback_called](
              std::reference_wrapper<const base::Feature> feature,
              std::string_view study_name, std::string_view group_name,
              bool old_is_enabled,
              bool new_is_enabled) { callback_called = true; }),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  base::HistogramTester histogram_tester;
  VariationsSeed seed;
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study1", "Group1", {},
                                                    {kTestRuntimeFeatureA.name})
                           .mutable_study(0);
  *seed.add_study() = *CreateTestRuntimeMutableSeed("Study2", "Group2", {},
                                                    {kTestRuntimeFeatureA.name})
                           .mutable_study(0);

  service.SimulateAndApplyRuntimeMutableChanges(seed);

  // Both studies independently succeeded in preparation.
  histogram_tester.ExpectBucketCount(
      kPrepareRuntimeMutableChangesResultMetric,
      PrepareRuntimeMutableChangesResult::kSuccess, 2);
  // Conflict was detected before mutations; batch aborted.
  histogram_tester.ExpectUniqueSample(
      kApplyRuntimeMutableChangesHasConflictingChangesMetric, true, 1);
  EXPECT_FALSE(callback_called);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_FALSE(
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          "Study1"));
  EXPECT_FALSE(
      base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
          "Study2"));
}

// Verifies that HasConflictingRuntimeMutableChanges detects overlapping study
// names between prepared changes. Note that duplicate study names in a seed are
// filtered out earlier by FilterAndValidateStudies(), but
// HasConflictingRuntimeMutableChanges verifies this as defense-in-depth.
TEST_F(VariationsServiceTest,
       ApplyRuntimeMutableChanges_HasConflictingChanges_OverlappingStudyNames) {
  VariationsService::RuntimeMutableChanges c1;
  c1.study_name = "Study1";
  c1.feature_names = {kTestRuntimeFeatureA.name};
  VariationsService::RuntimeMutableChanges c2;
  c2.study_name = "Study1";
  c2.feature_names = {kTestRuntimeFeatureB.name};
  std::vector<VariationsService::RuntimeMutableChanges> changes;
  changes.push_back(std::move(c1));
  changes.push_back(std::move(c2));
  EXPECT_TRUE(VariationsService::HasConflictingRuntimeMutableChanges(changes));
}

TEST_F(VariationsServiceTest,
       HasConflictingRuntimeMutableChanges_OverlappingTrialsToOverride) {
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Trial", "Group");
  VariationsService::RuntimeMutableChanges c1;
  c1.study_name = "Study1";
  c1.trial_to_override = trial;
  VariationsService::RuntimeMutableChanges c2;
  c2.study_name = "Study2";
  c2.trial_to_override = trial;
  std::vector<VariationsService::RuntimeMutableChanges> changes;
  changes.push_back(std::move(c1));
  changes.push_back(std::move(c2));
  EXPECT_TRUE(VariationsService::HasConflictingRuntimeMutableChanges(changes));
}

TEST_F(VariationsServiceTest,
       HasConflictingRuntimeMutableChanges_OverlappingPreviousOverrides) {
  VariationsService::RuntimeMutableChanges c1;
  c1.study_name = "Study1";
  c1.previous_override_to_replace = "Override1";
  VariationsService::RuntimeMutableChanges c2;
  c2.study_name = "Study2";
  c2.previous_override_to_replace = "Override1";
  std::vector<VariationsService::RuntimeMutableChanges> changes;
  changes.push_back(std::move(c1));
  changes.push_back(std::move(c2));
  EXPECT_TRUE(VariationsService::HasConflictingRuntimeMutableChanges(changes));
}

TEST_F(VariationsServiceTest, HasConflictingRuntimeMutableChanges_NoConflicts) {
  VariationsService::RuntimeMutableChanges c1;
  c1.study_name = "Study1";
  c1.feature_names = {kTestRuntimeFeatureA.name};
  c1.previous_override_to_replace = "Override1";
  VariationsService::RuntimeMutableChanges c2;
  c2.study_name = "Study2";
  c2.feature_names = {kTestRuntimeFeatureB.name};
  c2.previous_override_to_replace = "Override2";
  std::vector<VariationsService::RuntimeMutableChanges> changes;
  changes.push_back(std::move(c1));
  changes.push_back(std::move(c2));
  EXPECT_FALSE(VariationsService::HasConflictingRuntimeMutableChanges(changes));
}

// TODO(isherman): Add an integration test for saving and loading a safe seed,
// once the loading functionality is implemented on the seed store.

TEST_F(VariationsServiceTest, VariationsServiceSeedFetchingPauseResume) {
  VariationsService::EnableFetchForTesting();

  // Start with online connection so fetch can happen.
  network_tracker_->SetConnectionType(
      net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  // Keep intercepts_fetch = true (default).
  service.CancelCurrentRequestForTesting();

  // Pause fetching.
  service.SetSeedFetchingPaused(
      metrics::RuntimeMutableFeaturesHandlerBase::CreatePassKeyForTesting(),
      true);
  EXPECT_TRUE(service.IsSeedFetchingPaused());

  // Start repeated fetch (simulating startup).
  service.StartRepeatedVariationsSeedFetchForTesting();

  // Verify no request was made because it is paused.
  EXPECT_FALSE(service.fetch_attempted());

  // Resume fetching.
  service.SetSeedFetchingPaused(
      metrics::RuntimeMutableFeaturesHandlerBase::CreatePassKeyForTesting(),
      false);
  EXPECT_FALSE(service.IsSeedFetchingPaused());

  // Verify that resume immediately triggered a fetch.
  EXPECT_TRUE(service.fetch_attempted());
}

TEST_F(VariationsServiceTest,
       MaybeImportFirstRunSeedSkippedWhenSeedDatePresent) {
  {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);
    EXPECT_EQ(service.client()->take_seed_from_native_call_count(), 1);
  }

  // Once `kVariationsSeedDate` is stored in Local State (which happens in both
  // Local State and SeedFiles storage backends), first-run seed import is
  // skipped on subsequent startups.
  prefs_.SetTime(prefs::kVariationsSeedDate, base::Time::Now());

  {
    TestVariationsService service(
        std::make_unique<web_resource::TestRequestAllowedNotifier>(
            &prefs_, network_tracker_),
        &prefs_, GetMetricsStateManager(), true);
    EXPECT_EQ(service.client()->take_seed_from_native_call_count(), 0);
  }
}

TEST_F(VariationsServiceTest,
       MaybeImportFirstRunSeedWhenPendingNativeSeedPresent) {
  prefs_.SetTime(prefs::kVariationsSeedDate, base::Time::Now());

  auto client = std::make_unique<TestVariationsServiceClient>();
  client->set_has_pending_native_variations_seed(true);

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true,
      std::move(client));
  EXPECT_EQ(service.client()->take_seed_from_native_call_count(), 1);
}

// Verifies that a first-run seed that is still pending in native staging
// storage after being taken is cleared through the client once it is consumed.
// An empty seed is discarded right away, so the clear happens synchronously.
TEST_F(VariationsServiceTest, ClearsPendingNativeSeedOnceConsumed) {
  auto client = std::make_unique<TestVariationsServiceClient>();
  client->set_has_pending_native_variations_seed(true);
  client->set_native_seed(std::make_unique<SeedResponse>());

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true,
      std::move(client));
  EXPECT_EQ(service.client()->take_seed_from_native_call_count(), 1);
  EXPECT_EQ(service.client()->clear_native_seed_call_count(), 1);
}

// Verifies that the client is not asked to clear native staging storage when
// the seed was already removed from it by being taken.
TEST_F(VariationsServiceTest, DoesNotClearNativeSeedWhenNotPending) {
  auto client = std::make_unique<TestVariationsServiceClient>();
  client->set_native_seed(std::make_unique<SeedResponse>());

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true,
      std::move(client));
  EXPECT_EQ(service.client()->take_seed_from_native_call_count(), 1);
  EXPECT_EQ(service.client()->clear_native_seed_call_count(), 0);
}

TEST_F(VariationsServiceTest,
       RequestSeedKeyIdsHeaderRespectsLegacyKeyDistrust) {
  VariationsService::EnableFetchForTesting();

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), true);
  service.set_intercepts_fetch(false);

  net::HttpRequestHeaders intercepted_headers;
  service.test_url_loader_factory()->AddResponse(
      service.interception_url().spec(), "");
  service.test_url_loader_factory()->SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        intercepted_headers = request.headers;
      }));

  // While the legacy key is trusted, legacy Key ID 0 is advertised alongside
  // pinned IDs 1,2,3.
  ASSERT_FALSE(prefs_.GetBoolean(prefs::kVariationsLegacySeedKeyDistrusted));
  service.DoActualFetch();
  EXPECT_THAT(intercepted_headers.GetHeader("X-Seed-Key-Ids"),
              ::testing::Optional(std::string("1,2,3,0")));

  // Once the legacy key is distrusted, legacy Key ID 0 is omitted.
  prefs_.SetBoolean(prefs::kVariationsLegacySeedKeyDistrusted, true);
  service.DoActualFetch();
  EXPECT_THAT(intercepted_headers.GetHeader("X-Seed-Key-Ids"),
              ::testing::Optional(std::string("1,2,3")));
}

TEST_F(VariationsServiceTest,
       SimulateSeedStudiesOffThread_NotifiesObserverOnKillSwitch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kOffThreadVariationsSeedPostProcessing},
                                {kVariationsRuntimeMutability});

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_version_for_simulation(version_info::GetVersion());
  service.client()->set_ui_task_runner(
      base::SequencedTaskRunner::GetCurrentDefault());

  scoped_refptr<base::FieldTrial> active_trial =
      base::FieldTrialList::CreateFieldTrial("KillSwitchStudy", "Enabled");
  ASSERT_TRUE(active_trial);
  active_trial->Activate();

  VariationsSeed seed;
  Study* study = seed.add_study();
  study->set_name("KillSwitchStudy");
  study->set_consistency(Study::PERMANENT);
  study->set_default_experiment_name("Default");
  study->mutable_filter()->add_platform(
      ClientFilterableState::GetCurrentPlatform());
  study->mutable_filter()->set_is_enterprise(false);
  base::DictValue google_groups;
  google_groups.Set("Profile 1", base::ListValue().Append("123"));
  prefs_.SetDict(prefs::kVariationsGoogleGroups, std::move(google_groups));
  study->mutable_filter()->add_google_group(123);
  Study_Experiment* default_exp = study->add_experiment();
  default_exp->set_name("Default");
  default_exp->set_probability_weight(100);
  Study_Experiment* killed_exp = study->add_experiment();
  killed_exp->set_name("Enabled");
  killed_exp->set_probability_weight(0);
  killed_exp->set_type(Study_Experiment_Type_KILL_CRITICAL);

  TestVariationsServiceObserver observer;
  service.AddObserver(&observer);

  service.OnSeedStoreResult(/*is_delta_compressed=*/false,
                            /*store_success=*/true, std::move(seed));
  EXPECT_EQ(1, service.client()->is_enterprise_call_count());
  EXPECT_EQ(1, service.client()->enterprise_groups_call_count());
  EXPECT_EQ(0, observer.crticial_changes_notified());

  EXPECT_TRUE(base::test::RunUntil(
      [&] { return observer.crticial_changes_notified() == 1; }));
  service.RemoveObserver(&observer);
}

TEST_F(VariationsServiceTest,
       SimulateSeedStudiesOffThread_WorksWithRuntimeMutabilityEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->InitFromCommandLine(
      "OffThreadVariationsSeedPostProcessing,VariationsRuntimeMutability",
      /*disable_features=*/"");
  feature_list->EnableRuntimeMutability(
      kTestRuntimeFeatureA,
      /*pre_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
      /*post_mutation_callback=*/
      base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  ASSERT_TRUE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_version_for_simulation(version_info::GetVersion());

  scoped_refptr<base::FieldTrial> active_trial =
      base::FieldTrialList::CreateFieldTrial("KillSwitchStudy", "Enabled");
  ASSERT_TRUE(active_trial);
  active_trial->Activate();

  VariationsSeed seed = CreateTestRuntimeMutableSeed(
      "RuntimeStudy", "Group1", {}, {kTestRuntimeFeatureA.name});
  Study* kill_study = seed.add_study();
  kill_study->set_name("KillSwitchStudy");
  kill_study->set_consistency(Study::PERMANENT);
  kill_study->set_default_experiment_name("Default");
  Study_Experiment* default_exp = kill_study->add_experiment();
  default_exp->set_name("Default");
  default_exp->set_probability_weight(100);
  Study_Experiment* killed_exp = kill_study->add_experiment();
  killed_exp->set_name("Enabled");
  killed_exp->set_probability_weight(0);
  killed_exp->set_type(Study_Experiment_Type_KILL_BEST_EFFORT);

  TestVariationsServiceObserver observer;
  service.AddObserver(&observer);

  service.OnSeedStoreResult(/*is_delta_compressed=*/false,
                            /*store_success=*/true, std::move(seed));
  EXPECT_TRUE(service.runtime_simulation_called());
  EXPECT_FALSE(base::FeatureList::IsEnabled(kTestRuntimeFeatureA));
  EXPECT_EQ(0, observer.best_effort_changes_notified());

  EXPECT_TRUE(base::test::RunUntil(
      [&] { return observer.best_effort_changes_notified() == 1; }));
  service.RemoveObserver(&observer);
}

TEST_F(VariationsServiceTest,
       SimulateSeedStudiesOffThread_SupersedesOlderSimulation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kOffThreadVariationsSeedPostProcessing},
                                {kVariationsRuntimeMutability});

  TestVariationsService service(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service.client()->set_version_for_simulation(version_info::GetVersion());

  scoped_refptr<base::FieldTrial> active_trial =
      base::FieldTrialList::CreateFieldTrial("KillSwitchStudy", "Enabled");
  ASSERT_TRUE(active_trial);
  active_trial->Activate();

  auto make_kill_seed = [](Study_Experiment_Type kill_type) {
    VariationsSeed seed;
    Study* study = seed.add_study();
    study->set_name("KillSwitchStudy");
    study->set_consistency(Study::PERMANENT);
    study->set_default_experiment_name("Default");
    Study_Experiment* default_exp = study->add_experiment();
    default_exp->set_name("Default");
    default_exp->set_probability_weight(100);
    Study_Experiment* killed_exp = study->add_experiment();
    killed_exp->set_name("Enabled");
    killed_exp->set_probability_weight(0);
    killed_exp->set_type(kill_type);
    return seed;
  };

  TestVariationsServiceObserver observer;
  service.AddObserver(&observer);

  service.OnSeedStoreResult(
      /*is_delta_compressed=*/false, /*store_success=*/true,
      make_kill_seed(Study_Experiment_Type_KILL_BEST_EFFORT));
  service.OnSeedStoreResult(
      /*is_delta_compressed=*/false, /*store_success=*/true,
      make_kill_seed(Study_Experiment_Type_KILL_CRITICAL));

  EXPECT_TRUE(base::test::RunUntil(
      [&] { return observer.crticial_changes_notified() == 1; }));
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(0, observer.best_effort_changes_notified());
  service.RemoveObserver(&observer);
}

TEST_F(VariationsServiceTest,
       SimulateSeedStudiesOffThread_DestroyingServiceCancelsSafely) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOffThreadVariationsSeedPostProcessing);

  auto service = std::make_unique<TestVariationsService>(
      std::make_unique<web_resource::TestRequestAllowedNotifier>(
          &prefs_, network_tracker_),
      &prefs_, GetMetricsStateManager(), /*use_secure_url=*/true);
  service->client()->set_version_for_simulation(version_info::GetVersion());

  scoped_refptr<base::FieldTrial> active_trial =
      base::FieldTrialList::CreateFieldTrial("KillSwitchStudy", "Enabled");
  ASSERT_TRUE(active_trial);
  active_trial->Activate();

  VariationsSeed seed;
  Study* study = seed.add_study();
  study->set_name("KillSwitchStudy");
  study->set_consistency(Study::PERMANENT);
  study->set_default_experiment_name("Default");
  Study_Experiment* default_exp = study->add_experiment();
  default_exp->set_name("Default");
  default_exp->set_probability_weight(100);
  Study_Experiment* killed_exp = study->add_experiment();
  killed_exp->set_name("Enabled");
  killed_exp->set_probability_weight(0);
  killed_exp->set_type(Study_Experiment_Type_KILL_CRITICAL);

  TestVariationsServiceObserver observer;
  service->AddObserver(&observer);

  service->OnSeedStoreResult(/*is_delta_compressed=*/false,
                             /*store_success=*/true, std::move(seed));
  service->RemoveObserver(&observer);
  service.reset();

  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(0, observer.crticial_changes_notified());
}

}  // namespace variations
