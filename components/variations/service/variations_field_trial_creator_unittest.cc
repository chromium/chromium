// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/service/variations_field_trial_creator.h"

#include <stddef.h>
#include <stdint.h>

#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/base_switches.h"
#include "base/build_time.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_string_value_serializer.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_entropy_provider.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_mock_clock_override.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/version.h"
#include "base/version_info/channel.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "components/enterprise/browser/groups/groups_prefs.h"
#include "components/metrics/clean_exit_beacon.h"
#include "components/metrics/client_info.h"
#include "components/metrics/field_trials_provider.h"
#include "components/metrics/metrics_service.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/field_trial_config/field_trial_util.h"
#include "components/variations/field_trial_config/fieldtrial_testing_config.h"
#include "components/variations/metrics.h"
#include "components/variations/platform_field_trials.h"
#include "components/variations/pref_names.h"
#include "components/variations/proto/variations_seed.pb.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/service/buildflags.h"
#include "components/variations/service/safe_seed_manager.h"
#include "components/variations/service/variations_service.h"
#include "components/variations/service/variations_service_client.h"
#include "components/variations/variations_safe_seed_store.h"
#include "components/variations/variations_seed_store.h"
#include "components/variations/variations_switches.h"
#include "components/variations/variations_test_utils.h"
#include "components/version_info/channel.h"
#include "components/version_info/version_info.h"
#include "components/web_resource/resource_request_allowed_notifier_test_util.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/compression_utils.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/variations/seed_response.h"
#endif

namespace variations {
namespace {

using ::testing::_;
using ::testing::Ge;
using ::testing::NiceMock;
using ::testing::Return;

// Constants used to create the test seeds.
const char kTestSeedStudyName[] = "test";
const char kTestLimitedLayerStudyName[] = "test_study_in_limited_layer";
const char kTestSeedExperimentName[] = "abc";
const char kTestSafeSeedExperimentName[] = "abc.safe";
const int kTestSeedExperimentProbability = 100;
const char kTestSeedSerialNumber[] = "123";

// Constants used to mock the serialized seed state.
const char kTestSeedSerializedData[] = "a serialized seed, 100% realistic";
const char kTestSeedSignature[] = "a totally valid signature, I swear!";
const int kTestSeedMilestone = 90;

struct FetchAndLaunchTimeTestParams {
  // Inputs in relation to the current build time.
  const base::TimeDelta fetch_time;
  const base::TimeDelta launch_time;
};

std::unique_ptr<VariationsSeedStore> CreateSeedStore(
    PrefService* local_state,
    const base::FilePath& seed_file_dir) {
  return std::make_unique<VariationsSeedStore>(
      local_state, /*initial_seed=*/nullptr,
      /*signature_verification_enabled_on_load=*/true,
      /*signature_verification_enabled_on_receive=*/true,
      std::make_unique<VariationsSafeSeedStore>(local_state, seed_file_dir,
                                                version_info::Channel::UNKNOWN,
                                                /*entropy_providers=*/nullptr),
      version_info::Channel::UNKNOWN, seed_file_dir);
}

// Returns a seed with simple test data. The seed has a single study,
// "UMA-Uniformity-Trial-10-Percent", which has a single experiment, "abc", with
// probability weight 100.
VariationsSeed CreateTestSeed() {
  VariationsSeed seed;
  Study* study = seed.add_study();
  study->set_name(kTestSeedStudyName);
  study->set_consistency(Study::PERMANENT);
  study->set_default_experiment_name(kTestSeedExperimentName);
  Study_Experiment* experiment = study->add_experiment();
  experiment->set_name(kTestSeedExperimentName);
  experiment->set_probability_weight(kTestSeedExperimentProbability);
  seed.set_serial_number(kTestSeedSerialNumber);
  return seed;
}

// Returns a seed with a single permanent-consistency study. The study is
// constrained to all slots of a 100-slot limited-entropy-mode layer, and the
// study's single group has an experiment ID. 0 bits of entropy are consumed.
VariationsSeed CreateTestSeedWithLimitedEntropyLayer() {
  VariationsSeed seed;
  seed.set_serial_number(kTestSeedSerialNumber);

  auto* layer = seed.add_layers();
  layer->set_id(1);
  layer->set_num_slots(100);
  layer->set_entropy_mode(Layer::LIMITED);

  auto* layer_member = layer->add_members();
  layer_member->set_id(1);
  auto* slot = layer_member->add_slots();
  slot->set_start(0);
  slot->set_end(99);

  auto* study = seed.add_study();
  study->set_name(kTestLimitedLayerStudyName);
  study->set_consistency(Study::PERMANENT);
  study->set_activation_type(Study::ACTIVATE_ON_STARTUP);

  auto* experiment = study->add_experiment();
  experiment->set_name(kTestSeedExperimentName);
  experiment->set_probability_weight(1);
  experiment->set_google_web_experiment_id(111);

  auto* layer_member_reference = study->mutable_layer();
  layer_member_reference->set_layer_id(1);
  layer_member_reference->add_layer_member_ids(1);

  return seed;
}

VariationsSeed CreateTestSeedWithLimitedEntropyLayerUsingExcessiveEntropy() {
  VariationsSeed seed;
  seed.set_serial_number(kTestSeedSerialNumber);

  auto* layer = seed.add_layers();
  layer->set_id(1);
  layer->set_num_slots(1 << 20);
  layer->set_entropy_mode(Layer::LIMITED);

  // Add a tiny member, using only 1 slot (20 bits of entropy)
  auto* layer_member = layer->add_members();
  layer_member->set_id(1);
  auto* slot = layer_member->add_slots();
  slot->set_start(0);
  slot->set_end(0);

  // For completeness, add a large member, using all but 1 slot.
  layer_member = layer->add_members();
  layer_member->set_id(2);
  slot = layer_member->add_slots();
  slot->set_start(1);
  slot->set_end(layer->num_slots() - 1);

  // Add a study that uses the tiny member.
  Study* study = seed.add_study();
  study->set_name(kTestLimitedLayerStudyName);
  study->set_consistency(Study::PERMANENT);
  auto* layer_member_reference = study->mutable_layer();
  layer_member_reference->set_layer_id(1);
  layer_member_reference->add_layer_member_ids(1);

  // Add all platforms to the study's filter.
  auto* platforms = study->mutable_filter()->mutable_platform();
  for (int p = static_cast<int>(Study_Platform_Platform_MIN);
       p <= static_cast<int>(Study_Platform_Platform_MAX); ++p) {
    if (Study_Platform_IsValid(p)) {
      platforms->Add(static_cast<Study_Platform>(p));
    }
  }

  // Add 256 experiment arms, this uses an additional 8 bits of entropy. This
  // should be enough to exceed the entropy limit of the tiny member on all
  // platforms.
  for (int i = 1; i <= 256; ++i) {
    auto* experiment_1 = study->add_experiment();
    experiment_1->set_name(base::StrCat({"arm_", base::NumberToString(i)}));
    experiment_1->set_probability_weight(1);
    experiment_1->set_google_web_experiment_id(100000 + i);
  }

  return seed;
}

// Returns a seed with simple test data. The seed has a single study,
// "UMA-Uniformity-Trial-10-Percent", which has a single experiment,
// "abc.safe", with probability weight 100.
//
// Intended to be used when a "safe" seed is needed so that test expectations
// can distinguish between a regular and safe seeds.
VariationsSeed CreateTestSafeSeed() {
  VariationsSeed seed = CreateTestSeed();
  Study* study = seed.mutable_study(0);
  study->set_default_experiment_name(kTestSafeSeedExperimentName);
  study->mutable_experiment(0)->set_name(kTestSafeSeedExperimentName);
  return seed;
}

// A base::Time instance representing a time in the distant past. Here, it would
// return the start for epoch in Unix-like system (Jan 1, 1970).
base::Time DistantPast() {
  return base::Time::UnixEpoch();
}

#if BUILDFLAG(IS_ANDROID)
const char kTestSeedCountry[] = "in";

// Populates |seed| with simple test data, targetting only users in a specific
// country. The resulting seed will contain one study called "test", which
// contains one experiment called "abc" with probability weight 100, restricted
// just to users in |kTestSeedCountry|.
VariationsSeed CreateTestSeedWithCountryFilter() {
  VariationsSeed seed = CreateTestSeed();
  Study* study = seed.mutable_study(0);
  Study::Filter* filter = study->mutable_filter();
  filter->add_country(kTestSeedCountry);
  filter->add_platform(Study::PLATFORM_ANDROID);
  filter->add_platform(Study::PLATFORM_ANDROID_DESKTOP);
  return seed;
}

// Serializes |seed| to protobuf binary format.
std::string SerializeSeed(const VariationsSeed& seed) {
  std::string serialized_seed;
  seed.SerializeToString(&serialized_seed);
  return serialized_seed;
}
#endif  // BUILDFLAG(IS_ANDROID)

class MockSafeSeedManager : public SafeSeedManager {
 public:
  explicit MockSafeSeedManager(PrefService* local_state)
      : SafeSeedManager(local_state) {}

  MockSafeSeedManager(const MockSafeSeedManager&) = delete;
  MockSafeSeedManager& operator=(const MockSafeSeedManager&) = delete;

  ~MockSafeSeedManager() override = default;

  MOCK_CONST_METHOD0(GetSeedType, SeedType());
  MOCK_METHOD5(DoSetActiveSeedState,
               void(const std::string& seed_data,
                    const std::string& base64_seed_signature,
                    int seed_milestone,
                    ClientFilterableState* client_filterable_state,
                    base::Time seed_fetch_time));

  void SetActiveSeedState(
      std::string seed_data,
      std::string base64_seed_signature,
      int seed_milestone,
      std::unique_ptr<ClientFilterableState> client_filterable_state,
      base::Time seed_fetch_time) override {
    DoSetActiveSeedState(seed_data, base64_seed_signature, seed_milestone,
                         client_filterable_state.get(), seed_fetch_time);
  }
};

// TODO(crbug.com/40742801): Remove when fake VariationsServiceClient created.
class TestVariationsServiceClient : public VariationsServiceClient {
 public:
  TestVariationsServiceClient() = default;

  TestVariationsServiceClient(const TestVariationsServiceClient&) = delete;
  TestVariationsServiceClient& operator=(const TestVariationsServiceClient&) =
      delete;

  ~TestVariationsServiceClient() override = default;

  // VariationsServiceClient:
  base::Version GetVersionForSimulation() override { return base::Version(); }
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory()
      override {
    return nullptr;
  }
  network_time::NetworkTimeTracker* GetNetworkTimeTracker() override {
    return nullptr;
  }
  bool OverridesRestrictParameter(std::string* parameter) override {
    if (restrict_parameter_.empty()) {
      return false;
    }
    *parameter = restrict_parameter_;
    return true;
  }
  bool IsEnterprise() override { return false; }
  bool IsChromeEnterpriseCoreSupported() override { return true; }

 private:
  // VariationsServiceClient:
  version_info::Channel GetChannel() override {
    return version_info::Channel::UNKNOWN;
  }

  std::string restrict_parameter_;
};

class MockVariationsServiceClient : public TestVariationsServiceClient {
 public:
  MOCK_METHOD(std::optional<base::flat_set<std::string>>,
              GetAllProfilesKeys,
              (PrefService*),
              (override));
  MOCK_METHOD(Study::FormFactor, GetCurrentFormFactor, (), (override));
  MOCK_METHOD(void, ExitWithMessage, (const std::string&), (override));
};

class TestVariationsServiceClientWithoutEnterpriseSupport
    : public TestVariationsServiceClient {
 public:
  TestVariationsServiceClientWithoutEnterpriseSupport() = default;

  TestVariationsServiceClientWithoutEnterpriseSupport(
      const TestVariationsServiceClientWithoutEnterpriseSupport&) = delete;
  TestVariationsServiceClientWithoutEnterpriseSupport& operator=(
      const TestVariationsServiceClientWithoutEnterpriseSupport&) = delete;

  ~TestVariationsServiceClientWithoutEnterpriseSupport() override = default;

  // VariationsServiceClient:
  bool IsChromeEnterpriseCoreSupported() override { return false; }
};

class TestVariationsSeedStore : public VariationsSeedStore {
 public:
  explicit TestVariationsSeedStore(PrefService* local_state)
      : VariationsSeedStore(local_state,
                            /*initial_seed=*/nullptr,
                            /*signature_verification_enabled_on_load=*/true,
                            /*signature_verification_enabled_on_receive=*/true,
                            std::make_unique<VariationsSafeSeedStore>(
                                local_state,
                                /*seed_file_dir=*/base::FilePath(),
                                version_info::Channel::UNKNOWN,
                                /*entropy_providers=*/nullptr),
                            version_info::Channel::UNKNOWN,
                            /*seed_file_dir=*/base::FilePath()) {}

  TestVariationsSeedStore(const TestVariationsSeedStore&) = delete;
  TestVariationsSeedStore& operator=(const TestVariationsSeedStore&) = delete;

  ~TestVariationsSeedStore() override = default;

  bool LoadSeedSync(VariationsSeed* seed,
                    std::string* seed_data,
                    std::string* base64_signature) override {
    *seed = CreateTestSeed();
    *seed_data = kTestSeedSerializedData;
    *base64_signature = kTestSeedSignature;
    return true;
  }

  bool LoadSafeSeedSync(VariationsSeed* seed,
                        ClientFilterableState* client_state) override {
    if (has_unloadable_safe_seed_) {
      return false;
    }

    *seed = CreateTestSafeSeed();
    return true;
  }

  void set_has_unloadable_safe_seed(bool is_unloadable) {
    has_unloadable_safe_seed_ = is_unloadable;
  }

 private:
  // Whether to simulate having an unloadable (e.g. corrupted, empty, etc.) safe
  // seed.
  bool has_unloadable_safe_seed_ = false;
};

#if BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)
// Associates a mock testing config, instead of the one defined in
// fieldtrial_testing_config.json.
void AssociateMockTestingConfig(Study::Platform platform,
                                Study::FormFactor form_factor,
                                base::FeatureList* feature_list) {
  AssociateParamsFromFieldTrialConfig(
      {.studies =
           {{.name = "UnitTest",
             .experiments = {{.name = "Enabled",
                              .platforms = {platform},
                              .params = {{"x", "1"}},
                              .enable_features = {"UnitTestEnabled"}}}}}},
      platform, form_factor, feature_list);
}
#endif  // BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)

class TestVariationsFieldTrialCreator : public VariationsFieldTrialCreator {
 public:
  TestVariationsFieldTrialCreator(
      PrefService* local_state,
      TestVariationsServiceClient* client,
      SafeSeedManager* safe_seed_manager,
      const base::FilePath user_data_dir = base::FilePath(),
      metrics::StartupVisibility startup_visibility =
          metrics::StartupVisibility::kUnknown)
      : VariationsFieldTrialCreator(
            client,
            // Pass a VariationsSeedStore to base class.
            CreateSeedStore(local_state, user_data_dir)),
        enabled_state_provider_(/*consent=*/true, /*enabled=*/true),
        // Instead, use a TestVariationsSeedStore as the member variable.
        seed_store_(local_state),
        safe_seed_manager_(safe_seed_manager) {
    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        local_state, &enabled_state_provider_, std::wstring(), user_data_dir,
        startup_visibility);
    metrics_state_manager_->InstantiateFieldTrialList();
  }

  TestVariationsFieldTrialCreator(const TestVariationsFieldTrialCreator&) =
      delete;
  TestVariationsFieldTrialCreator& operator=(
      const TestVariationsFieldTrialCreator&) = delete;

  ~TestVariationsFieldTrialCreator() override = default;

  // A convenience wrapper around SetUpFieldTrials() which passes default values
  // for uninteresting params.
  bool SetUpFieldTrials() {
    PlatformFieldTrials platform_field_trials;
    return VariationsFieldTrialCreator::SetUpFieldTrials(
        /*variation_ids=*/std::vector<std::string>(),
        std::vector<base::FeatureList::FeatureOverrideInfo>(),
        std::make_unique<base::FeatureList>(), metrics_state_manager_.get(),
        &platform_field_trials, safe_seed_manager_,
        metrics_state_manager_->GetLowEntropySource(),
        *metrics_state_manager_->CreateEntropyProviders(
            /*enable_limited_entropy_mode=*/false));
  }

  // Passthrough, to expose the underlying method to tests without making it
  // public.
  base::flat_set<uint64_t> GetGoogleGroupsFromPrefs() {
    return VariationsFieldTrialCreator::GetGoogleGroupsFromPrefs();
  }

  base::flat_set<std::string> GetEnterpriseGroupsFromPrefs() {
    return VariationsFieldTrialCreator::GetEnterpriseGroupsFromPrefs();
  }

  TestVariationsSeedStore* seed_store() { return &seed_store_; }

 protected:
#if BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)
  // We override this method so that a mock testing config is used instead of
  // the one defined in fieldtrial_testing_config.json.
  void ApplyFieldTrialTestingConfig(base::FeatureList* feature_list) override {
    AssociateMockTestingConfig(GetPlatform(), GetCurrentFormFactor(),
                               feature_list);
  }
#endif  // BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)

 private:
  VariationsSeedStore* GetSeedStore() override { return &seed_store_; }

  metrics::TestEnabledStateProvider enabled_state_provider_;
  TestVariationsSeedStore seed_store_;
  const raw_ptr<SafeSeedManager> safe_seed_manager_;
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
};

class FieldTrialCreatorTest : public ::testing::Test {
 public:
  FieldTrialCreatorTest() = default;
  FieldTrialCreatorTest(const FieldTrialCreatorTest&) = delete;
  FieldTrialCreatorTest& operator=(const FieldTrialCreatorTest&) = delete;
  ~FieldTrialCreatorTest() override = default;

  void SetUp() override {
    // Register the prefs used by the metrics and variations services.
    metrics::MetricsService::RegisterPrefs(local_state_.registry());
    VariationsService::RegisterPrefs(local_state_.registry());
    enterprise_groups::RegisterLocalStatePrefs(local_state_.registry());

    // Create a new temp dir for each test, to avoid cross test contamination.
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    // These tests validate the setup features and field trials: initialize
    // them to null on each test to mimic fresh startup.
    scoped_feature_list_.InitWithNullFeatureAndFieldTrialLists();

    // Do not use the static field trial testing config data. Perform the
    // "real" feature and field trial setup.
    DisableTestingConfig();
  }

  void TearDown() override {
    FieldTrialsProvider::ClearSeedHasActiveLimitedLayerForTesting();
  }

  PrefService* local_state() { return &local_state_; }

  const base::FilePath user_data_dir_path() const {
    return temp_dir_.GetPath();
  }

  const base::FilePath seed_file_path() const {
    return user_data_dir_path().AppendASCII("VariationsSeedV1");
  }

  // Writes the given latest seed to its seed file and to Local State.
  // Does the necessary setup for allowing empty seed signatures for test
  // purposes.
  void SetUpLatestSeedAndEmptySignature(const VariationsSeed& seed) {
    std::string serialized_seed = seed.SerializeAsString();
    std::string compressed_seed;
    compression::GzipCompress(serialized_seed, &compressed_seed);

    // Write the seed for the seed file experiment's treatment-group clients.
    CHECK(base::WriteFile(seed_file_path(), compressed_seed));

    // Write the seed for the seed file experiment's control-group clients.
    local_state()->SetString(
        prefs::kVariationsCompressedSeed,
        base::Base64EncodeEarlyStartup(base::as_byte_span(compressed_seed)));

    // Allows and writes an empty signature for the test seed.
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kAcceptEmptySeedSignatureForTesting);
    local_state()->SetString(prefs::kVariationsSeedSignature, "");
  }

  // Writes `seed` signed with a freshly generated hybrid key pair for `key_id`
  // into `pref_keys` in Local State, runs `SetUpFieldTrials()` for `seed_type`,
  // and verifies no feature was accessed before `base::FeatureList`
  // registration.
  bool RunSetUpFieldTrialsWithHybridSignedSeed(
      const VariationsSeed& seed,
      uint32_t key_id,
      const SignedSeedPrefKeys& pref_keys,
      SeedType seed_type) {
    TestHybridKeyPair key_pair;
    base::ScopedClosureRunner key_override =
        VariationsSeedStore::OverridePinnedHybridKeyForTesting(
            key_id, key_pair.mldsa_public_key(), key_pair.ecdsa_public_key());

    const std::string serialized_seed = seed.SerializeAsString();
    std::string compressed_seed;
    CHECK(compression::GzipCompress(serialized_seed, &compressed_seed));

    local_state()->SetString(
        pref_keys.base64_compressed_data_key,
        base::Base64EncodeEarlyStartup(base::as_byte_span(compressed_seed)));
    local_state()->SetString(pref_keys.base64_signature_key,
                             key_pair.SignHeader(serialized_seed, key_id));
    local_state()->CommitPendingWrite();

    TestVariationsServiceClient variations_service_client;
    std::unique_ptr<VariationsSeedStore> seed_store =
        CreateSeedStore(local_state(), user_data_dir_path());
    VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                    std::move(seed_store));

    metrics::TestEnabledStateProvider enabled_state_provider(/*consent=*/true,
                                                             /*enabled=*/true);
    std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager =
        metrics::MetricsStateManager::Create(local_state(),
                                             &enabled_state_provider,
                                             std::wstring(), base::FilePath());
    metrics_state_manager->InstantiateFieldTrialList();

    PlatformFieldTrials platform_field_trials;
    NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
    ON_CALL(safe_seed_manager, GetSeedType()).WillByDefault(Return(seed_type));

    EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));
    EXPECT_FALSE(base::FeatureList::GetInstance());

    const bool result = field_trial_creator.SetUpFieldTrials(
        /*variation_ids=*/{},
        std::vector<base::FeatureList::FeatureOverrideInfo>(),
        std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
        &platform_field_trials, &safe_seed_manager,
        metrics_state_manager->GetLowEntropySource(),
        *metrics_state_manager->CreateEntropyProviders(
            /*enable_limited_entropy_mode=*/false));

    const base::Feature* early_feature =
        base::FeatureList::GetEarlyAccessedFeatureForTesting();
    EXPECT_FALSE(early_feature)
        << "Accessed feature before FeatureList registration: "
        << early_feature->name;
    return result;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  TestingPrefServiceSimple local_state_;
  base::ScopedTempDir temp_dir_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
};

class FieldTrialCreatorFetchAndLaunchTimeTest
    : public FieldTrialCreatorTest,
      public ::testing::WithParamInterface<FetchAndLaunchTimeTestParams> {};

constexpr FetchAndLaunchTimeTestParams kAllFetchAndLaunchTimes[] = {
    // Verify that when the binary is newer than the most recent seed, the
    // seed is applied as long as it was downloaded within the last 30 days.
    {.fetch_time = -base::Days(29), .launch_time = base::Days(1)},
    // Verify that when the binary is older than the most recent seed, the
    // seed is applied even though it was downloaded more than 30 days ago.
    {.fetch_time = base::Days(1), .launch_time = base::Days(32)},
};

INSTANTIATE_TEST_SUITE_P(All,
                         FieldTrialCreatorFetchAndLaunchTimeTest,
                         ::testing::ValuesIn(kAllFetchAndLaunchTimes));

// Verify that unexpired seeds are used.
TEST_P(FieldTrialCreatorFetchAndLaunchTimeTest,
       SetUpFieldTrials_ValidSeed_NotExpired) {
  const auto& test_case = GetParam();
  // Fast forward the clock to build time.
  base::ScopedMockClockOverride mock_clock;
  base::Time build_time = base::GetBuildTime();
  mock_clock.Advance(build_time - base::Time::Now());

  // The seed should be used, so the safe seed manager should be informed of
  // the active seed state.
  const base::Time seed_fetch_time = build_time + test_case.fetch_time;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  EXPECT_CALL(safe_seed_manager,
              DoSetActiveSeedState(kTestSeedSerializedData, kTestSeedSignature,
                                   kTestSeedMilestone, _, seed_fetch_time))
      .Times(1);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Simulate the seed being stored.
  field_trial_creator.seed_store()
      ->GetSeedReaderWriterForTesting()
      ->SetFetchTime(seed_fetch_time);

  // Simulate a seed from an earlier (i.e. valid) milestone.
  local_state()->SetInteger(prefs::kVariationsSeedMilestone,
                            kTestSeedMilestone);

  // Fast forward the clock to launch_time and check that field trials are
  // created from the seed at launch_time. Since the test study has only one
  // experiment with 100% probability weight, we must be part of it.
  mock_clock.Advance(test_case.launch_time);
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(field_trial_creator.SetUpFieldTrials());
  EXPECT_EQ(kTestSeedExperimentName,
            base::FieldTrialList::FindFullName(kTestSeedStudyName));

  // Verify metrics.
  histogram_tester.ExpectUniqueSample("Variations.CreateTrials.SeedExpiry",
                                      VariationsSeedExpiry::kNotExpired, 1);
  int freshness_in_minutes =
      (test_case.launch_time - test_case.fetch_time).InDays() * 24 * 60;
  histogram_tester.ExpectUniqueSample("Variations.SeedFreshness",
                                      freshness_in_minutes, 1);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kRegularSeedUsed, 1);
  histogram_tester.ExpectUniqueSample("Variations.AppliedSeed.Size",
                                      strlen(kTestSeedSerializedData), 1);
}

TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_ValidSeed_NoLastFetchTime) {
  // With a valid seed on first run, the safe seed manager should be informed of
  // the active seed state. The last fetch time in this case is expected to be
  // inferred to be recent.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  const base::Time start_time = base::Time::Now();
  EXPECT_CALL(safe_seed_manager,
              DoSetActiveSeedState(kTestSeedSerializedData, kTestSeedSignature,
                                   _, _, Ge(start_time)))
      .Times(1);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Simulate a first run by leaving fetch time empty.
  EXPECT_EQ(base::Time(),
            field_trial_creator.seed_store()->GetLatestSeedFetchTime());

  // Check that field trials are created from the seed. Since the test study has
  // only one experiment with 100% probability weight, we must be part of it.
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials());
  EXPECT_EQ(base::FieldTrialList::FindFullName(kTestSeedStudyName),
            kTestSeedExperimentName);

  // Verify metrics. The seed freshness metric should be recorded with a value
  // of 0 on first run.
  histogram_tester.ExpectUniqueSample("Variations.CreateTrials.SeedExpiry",
                                      VariationsSeedExpiry::kFetchTimeMissing,
                                      1);
  histogram_tester.ExpectUniqueSample("Variations.SeedFreshness", 0, 1);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kRegularSeedUsed, 1);
}

// Verify that a regular seed can be used when the milestone with which the seed
// was fetched is unknown. This can happen if the seed was fetched before the
// milestone pref was added.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_ValidSeed_NoMilestone) {
  // The regular seed should be used, so the safe seed manager should be
  // informed of the active seed state.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  const int minutes = 45;
  const base::Time seed_fetch_time = base::Time::Now() - base::Minutes(minutes);
  EXPECT_CALL(safe_seed_manager,
              DoSetActiveSeedState(kTestSeedSerializedData, kTestSeedSignature,
                                   0, _, seed_fetch_time))
      .Times(1);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Simulate the seed being stored.
  field_trial_creator.seed_store()
      ->GetSeedReaderWriterForTesting()
      ->SetFetchTime(seed_fetch_time);

  // Simulate the absence of a milestone by leaving
  // |prefs::kVariationsSeedMilestone| empty.
  EXPECT_EQ(0, local_state()->GetInteger(prefs::kVariationsSeedMilestone));

  // Check that field trials are created from the seed. Since the test study has
  // only one experiment with 100% probability weight, we must be part of it.
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials());
  EXPECT_EQ(base::FieldTrialList::FindFullName(kTestSeedStudyName),
            kTestSeedExperimentName);

  // Verify metrics.
  histogram_tester.ExpectUniqueSample("Variations.CreateTrials.SeedExpiry",
                                      VariationsSeedExpiry::kNotExpired, 1);
  histogram_tester.ExpectUniqueSample("Variations.SeedFreshness", minutes, 1);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kRegularSeedUsed, 1);
}

// Verify that no seed is applied when the seed has expired.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_ExpiredSeed) {
  // When the seed is has expired, no field trials should be created from the
  // seed. Hence, no active state should be passed to the safe seed manager.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());
  // Simulate a seed that is fetched a long time ago and should definitely
  // have expired.
  field_trial_creator.seed_store()
      ->GetSeedReaderWriterForTesting()
      ->SetFetchTime(DistantPast());

  // Check that field trials are not created from the expired seed.
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify metrics. The seed freshness metric should not be recorded for an
  // expired seed.
  histogram_tester.ExpectUniqueSample("Variations.CreateTrials.SeedExpiry",
                                      VariationsSeedExpiry::kExpired, 1);
  histogram_tester.ExpectTotalCount("Variations.SeedFreshness", 0);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kExpiredRegularSeedNotUsed, 1);
}

// Verify that a regular seed is not used when the milestone with which it was
// fetched is greater than the client's milestone.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_FutureMilestone) {
  const int future_seed_milestone =
      version_info::GetMajorVersionNumberAsInt() + 5;

  // When the seed is associated with a future milestone (relative to the
  // client's milestone), no field trials should be created from the seed.
  // Hence, no active state should be passed to the safe seed manager.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Simulate a seed from a future milestone.
  local_state()->SetInteger(prefs::kVariationsSeedMilestone,
                            future_seed_milestone);

  // Check that field trials are not created from the seed.
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Variations.SeedUsage", SeedUsage::kRegularSeedForFutureMilestoneNotUsed,
      1);
}

// Verify that unexpired safe seeds are used.
// TODO(crbug.com/465773235): test is flaky.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_SetUpFieldTrials_ValidSafeSeed_NewBinaryUsesSeed \
  DISABLED_SetUpFieldTrials_ValidSafeSeed_NewBinaryUsesSeed
#else
#define MAYBE_SetUpFieldTrials_ValidSafeSeed_NewBinaryUsesSeed \
  SetUpFieldTrials_ValidSafeSeed_NewBinaryUsesSeed
#endif
TEST_P(FieldTrialCreatorFetchAndLaunchTimeTest,
       MAYBE_SetUpFieldTrials_ValidSafeSeed_NewBinaryUsesSeed) {
  const auto& test_case = GetParam();
  // Fast forward the clock to build time.
  base::ScopedMockClockOverride mock_clock;
  base::Time build_time = base::GetBuildTime();
  mock_clock.Advance(build_time - base::Time::Now());

  // With a valid safe seed, the safe seed manager should not be informed of
  // the active seed state. This is an optimization to avoid saving a safe
  // seed when already running in safe mode.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kSafeSeed));
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Simulate the safe seed being stored.
  local_state()->SetTime(prefs::kVariationsSafeSeedFetchTime,
                         build_time + test_case.fetch_time);

  // Fast forward the clock to launch_time and check that field trials are
  // created from the safe seed. Since the test study has only one experiment
  // with 100% probability weight, we must be part of it.
  mock_clock.Advance(test_case.launch_time);
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials());
  EXPECT_EQ(kTestSafeSeedExperimentName,
            base::FieldTrialList::FindFullName(kTestSeedStudyName));

  // Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Variations.SafeMode.CreateTrials.SeedExpiry",
      VariationsSeedExpiry::kNotExpired, 1);
  int freshness_in_minutes =
      (test_case.launch_time - test_case.fetch_time).InDays() * 24 * 60;
  histogram_tester.ExpectUniqueSample("Variations.SeedFreshness",
                                      freshness_in_minutes, 1);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kSafeSeedUsed, 1);
}

// Verify that Chrome does not apply a variations seed when Chrome should run in
// Variations Safe Mode but the safe seed is unloadable.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_UnloadableSafeSeedNotUsed) {
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kSafeSeed));

  // When falling back to client-side defaults, the safe seed manager should not
  // be informed of the active seed state.
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());
  field_trial_creator.seed_store()->set_has_unloadable_safe_seed(true);

  base::HistogramTester histogram_tester;

  // Verify that field trials were not set up.
  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that Chrome did not apply the safe seed.
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kUnloadableSafeSeedNotUsed, 1);
}

// Verify that valid safe seeds with missing download times are applied.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_ValidSafeSeed_NoLastFetchTime) {
  // With a valid safe seed, the safe seed manager should not be informed of the
  // active seed state. This is an optimization to avoid saving a safe seed when
  // already running in safe mode.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kSafeSeed));
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Verify that the safe seed does not have a fetch time.
  EXPECT_EQ(base::Time(),
            local_state()->GetTime(prefs::kVariationsSafeSeedFetchTime));

  // Check that field trials are created from the safe seed. Since the test
  // study has only one experiment with 100% probability weight, we must be part
  // of it.
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials());
  EXPECT_EQ(kTestSafeSeedExperimentName,
            base::FieldTrialList::FindFullName(kTestSeedStudyName));

  // Verify metrics. The freshness should not be recorded when the fetch time is
  // missing.
  histogram_tester.ExpectUniqueSample(
      "Variations.SafeMode.CreateTrials.SeedExpiry",
      VariationsSeedExpiry::kFetchTimeMissing, 1);
  histogram_tester.ExpectTotalCount("Variations.SeedFreshness", 0);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kSafeSeedUsed, 1);
}

// Verify that no seed is applied when (i) safe mode is triggered and (ii) the
// loaded safe seed has expired.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_ExpiredSafeSeed) {
  // The safe seed manager should not be informed of the active seed state.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kSafeSeed));
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());
  // Simulate a safe seed that is fetched a long time ago and should definitely
  // have expired.
  local_state()->SetTime(prefs::kVariationsSafeSeedFetchTime, DistantPast());

  // Check that field trials are not created from the expired seed.
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify metrics. The seed freshness metric should not be recorded for an
  // expired seed.
  histogram_tester.ExpectUniqueSample(
      "Variations.SafeMode.CreateTrials.SeedExpiry",
      VariationsSeedExpiry::kExpired, 1);
  histogram_tester.ExpectTotalCount("Variations.SeedFreshness", 0);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kExpiredSafeSeedNotUsed, 1);
}

// Verify that no seed is applied when (i) safe mode is triggered and (ii) the
// loaded safe seed was fetched with a future milestone.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_SafeSeedForFutureMilestone) {
  const int future_seed_milestone =
      version_info::GetMajorVersionNumberAsInt() + 5;

  // The safe seed manager should not be informed of the active seed state.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kSafeSeed));
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Simulate a safe seed that was fetched with a future milestone.
  local_state()->SetInteger(prefs::kVariationsSafeSeedMilestone,
                            future_seed_milestone);

  // Check that field trials are not created from the safe seed.
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Variations.SeedUsage", SeedUsage::kSafeSeedForFutureMilestoneNotUsed, 1);
}

// Verify that no seed is applied when null seed is triggered.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_NullSeed) {
  // The safe seed manager should not be informed of the active seed state.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kNullSeed));
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Check that field trials are not created from the null seed.
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify metrics.
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kNullSeedUsed, 1);
}

TEST_F(FieldTrialCreatorTest,
       SetUpFieldTrials_NullSeedDoesNotReadSafeSeedFile) {
  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true, /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(),
      user_data_dir_path());
  metrics_state_manager->InstantiateFieldTrialList();
  SetUpSeedFileTrial(kSeedFilesGroup);
  ASSERT_TRUE(base::FieldTrialList::CreateFieldTrial(
      kSafeSeedStartupReadTrial, kSafeSeedStartupReadTreatmentGroup));

  const base::FilePath safe_seed_file =
      user_data_dir_path().AppendASCII("VariationsSafeSeedV2");
  ASSERT_TRUE(base::WriteFile(safe_seed_file, "must remain unread"));

  MockEntropyProviders entropy_providers(
      MockEntropyProviders::Results{.low_entropy = kAlwaysUseLastGroup});
  base::HistogramTester histogram_tester;
  auto seed_store = std::make_unique<VariationsSeedStore>(
      local_state(), /*initial_seed=*/nullptr,
      /*signature_verification_enabled_on_load=*/false,
      /*signature_verification_enabled_on_receive=*/false,
      std::make_unique<VariationsSafeSeedStore>(
          local_state(), user_data_dir_path(), version_info::Channel::DEV,
          &entropy_providers),
      version_info::Channel::DEV, user_data_dir_path(), &entropy_providers);
  TestVariationsServiceClient variations_service_client;
  VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                  std::move(seed_store));
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  ON_CALL(safe_seed_manager, GetSeedType())
      .WillByDefault(Return(SeedType::kNullSeed));
  PlatformFieldTrials platform_field_trials;

  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials(
      /*variation_ids=*/{},
      std::vector<base::FeatureList::FeatureOverrideInfo>(),
      std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
      &platform_field_trials, &safe_seed_manager,
      /*add_entropy_source_to_variations_ids=*/true, entropy_providers));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kSafeSeedStartupReadTrial));
  histogram_tester.ExpectTotalCount("Variations.SeedFileReadResult.Safe", 0);
  EXPECT_TRUE(base::PathExists(safe_seed_file));
}

TEST_F(FieldTrialCreatorTest, LoadSeedFromTestSeedJsonPath) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath test_seed_file =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("TEST SEED"));

  // This seed contains the data for a test experiment.
  base::WriteFile(test_seed_file,
                  base::StringPrintf("{\"variations_compressed_seed\": \"%s\","
                                     "\"variations_seed_signature\": \"%s\"}",
                                     TestSeedData().base64_compressed_data,
                                     TestSeedData().base64_signature));

  base::CommandLine::ForCurrentProcess()->AppendSwitchPath(
      variations::switches::kVariationsTestSeedJsonPath, test_seed_file);

  // Use a real VariationsFieldTrialCreator and VariationsSeedStore to exercise
  // the VariationsSeedStore::LoadSeedSync() logic.
  TestVariationsServiceClient variations_service_client;
  auto seed_store = CreateSeedStore(local_state(), seed_file_path());
  VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                  std::move(seed_store));
  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true,
      /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  PlatformFieldTrials platform_field_trials;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  ASSERT_FALSE(
      base::FieldTrialList::TrialExists(TestSeedData().study_names[0]));

  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials(
      /*variation_ids=*/{},
      std::vector<base::FeatureList::FeatureOverrideInfo>(),
      std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
      &platform_field_trials, &safe_seed_manager,
      metrics_state_manager->GetLowEntropySource(),
      *metrics_state_manager->CreateEntropyProviders(
          /*enable_limited_entropy_mode=*/false)));

  EXPECT_TRUE(base::FieldTrialList::TrialExists(TestSeedData().study_names[0]));
  EXPECT_EQ(
      local_state()->GetInteger(prefs::kVariationsFailedToFetchSeedStreak), 0);
  EXPECT_EQ(local_state()->GetInteger(prefs::kVariationsCrashStreak), 0);
}

TEST_F(FieldTrialCreatorTest,
       LoadSeedFromTestSeedJsonPath_LegacyKeyDistrustedExitsWithMessage) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath test_seed_file =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("TEST SEED"));

  ASSERT_TRUE(base::WriteFile(
      test_seed_file,
      base::StringPrintf("{\"variations_compressed_seed\": \"%s\","
                         "\"variations_seed_signature\": \"%s\"}",
                         TestSeedData().base64_compressed_data,
                         TestSeedData().base64_signature)));

  // Simulate a profile that previously verified a hybrid-signed seed.
  local_state()->SetBoolean(prefs::kVariationsLegacySeedKeyDistrusted, true);

  base::CommandLine::ForCurrentProcess()->AppendSwitchPath(
      variations::switches::kVariationsTestSeedJsonPath, test_seed_file);

  NiceMock<MockVariationsServiceClient> variations_service_client;
  EXPECT_CALL(
      variations_service_client,
      ExitWithMessage(::testing::HasSubstr("Failed to store seed data")))
      .Times(1);

  auto seed_store = CreateSeedStore(local_state(), seed_file_path());
  VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                  std::move(seed_store));
  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true,
      /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  PlatformFieldTrials platform_field_trials;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials(
      /*variation_ids=*/{},
      std::vector<base::FeatureList::FeatureOverrideInfo>(),
      std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
      &platform_field_trials, &safe_seed_manager,
      metrics_state_manager->GetLowEntropySource(),
      *metrics_state_manager->CreateEntropyProviders(
          /*enable_limited_entropy_mode=*/false)));

  EXPECT_FALSE(
      base::FieldTrialList::TrialExists(TestSeedData().study_names[0]));
  // The one-way distrust pref must not be reset by a test seed.
  EXPECT_TRUE(
      local_state()->GetBoolean(prefs::kVariationsLegacySeedKeyDistrusted));
}

TEST_F(FieldTrialCreatorTest,
       LoadSeedFromTestSeedJsonPath_InvalidSignatureExitsWithMessage) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath test_seed_file =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("TEST SEED"));

  ASSERT_TRUE(base::WriteFile(
      test_seed_file,
      base::StringPrintf("{\"variations_compressed_seed\": \"%s\","
                         "\"variations_seed_signature\": \"invalid_sig\"}",
                         TestSeedData().base64_compressed_data)));

  base::CommandLine::ForCurrentProcess()->AppendSwitchPath(
      variations::switches::kVariationsTestSeedJsonPath, test_seed_file);

  NiceMock<MockVariationsServiceClient> variations_service_client;
  EXPECT_CALL(
      variations_service_client,
      ExitWithMessage(::testing::HasSubstr("Failed to store seed data")))
      .Times(1);

  auto seed_store = CreateSeedStore(local_state(), seed_file_path());
  VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                  std::move(seed_store));
  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true,
      /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  PlatformFieldTrials platform_field_trials;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  EXPECT_FALSE(field_trial_creator.SetUpFieldTrials(
      /*variation_ids=*/{},
      std::vector<base::FeatureList::FeatureOverrideInfo>(),
      std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
      &platform_field_trials, &safe_seed_manager,
      metrics_state_manager->GetLowEntropySource(),
      *metrics_state_manager->CreateEntropyProviders(
          /*enable_limited_entropy_mode=*/false)));
  EXPECT_FALSE(
      base::FieldTrialList::TrialExists(TestSeedData().study_names[0]));
}

TEST_F(FieldTrialCreatorTest, SetUpFieldTrialsWithHybridSignedSeed) {
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(RunSetUpFieldTrialsWithHybridSignedSeed(
      CreateTestSeed(), /*key_id=*/1, kRegularSeedPrefKeys,
      SeedType::kRegularSeed));

  EXPECT_EQ(kTestSeedExperimentName,
            base::FieldTrialList::FindFullName(kTestSeedStudyName));
  EXPECT_TRUE(
      local_state()->GetBoolean(prefs::kVariationsLegacySeedKeyDistrusted));
  histogram_tester.ExpectUniqueSample("Variations.LoadSeedSignature",
                                      VerifySignatureResult::kValidSignature,
                                      1);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kRegularSeedUsed, 1);
}

TEST_F(FieldTrialCreatorTest, SetUpFieldTrialsWithHybridSignedSafeSeed) {
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(RunSetUpFieldTrialsWithHybridSignedSeed(
      CreateTestSafeSeed(), /*key_id=*/2, kSafeSeedPrefKeys,
      SeedType::kSafeSeed));

  EXPECT_EQ(kTestSafeSeedExperimentName,
            base::FieldTrialList::FindFullName(kTestSeedStudyName));
  EXPECT_FALSE(
      local_state()->GetBoolean(prefs::kVariationsLegacySeedKeyDistrusted));
  histogram_tester.ExpectUniqueSample(
      "Variations.SafeMode.LoadSafeSeed.SignatureValidity",
      VerifySignatureResult::kValidSignature, 1);
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      SeedUsage::kSafeSeedUsed, 1);
}

TEST_F(FieldTrialCreatorTest, LoadPermanentConsistencyCountry) {
  struct {
    const char* permanent_overridden_country_before;
    // Country and version previously stored.
    const char* permanent_consistency_country_before;
    const char* version_before;
    // Current version.
    const char* version;
    // NULL indicates that no latest country code is present.
    const char* latest_country_code;
    // Country and version expected to be stored after the call.
    const char* permanent_consistency_country_after;
    const char* version_after;
    std::string expected_country;
    LoadPermanentConsistencyCountryResult expected_result;
  } test_cases[] = {
      // Existing permanent overridden country.
      {"ca", "us", "20.0.0.0", "20.0.0.0", "us", "us", "20.0.0.0", "ca",
       LoadPermanentConsistencyCountryResult::kHasPermanentOverriddenCountry},
      {"us", "us", "20.0.0.0", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kHasPermanentOverriddenCountry},
      {"ca", "", "", "20.0.0.0", "", "", "", "ca",
       LoadPermanentConsistencyCountryResult::kHasPermanentOverriddenCountry},

      // Existing pref value present for this version.
      {"", "us", "20.0.0.0", "20.0.0.0", "ca", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kHasBothVersionEqCountryNeq},
      {"", "us", "20.0.0.0", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kHasBothVersionEqCountryEq},
      {"", "us", "20.0.0.0", "20.0.0.0", "", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kHasPrefNoSeedVersionEq},

      // Existing pref value present for a different version.
      {"", "ca", "19.0.0.0", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kHasBothVersionNeqCountryNeq},
      {"", "us", "19.0.0.0", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kHasBothVersionNeqCountryEq},
      {"", "ca", "19.0.0.0", "20.0.0.0", "", "ca", "19.0.0.0", "",
       LoadPermanentConsistencyCountryResult::kHasPrefNoSeedVersionNeq},

      // No existing pref value present.
      {"", "", "", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kNoPrefHasSeed},
      {"", "", "", "20.0.0.0", "", "", "", "",
       LoadPermanentConsistencyCountryResult::kNoPrefNoSeed},
      {"", "", "", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kNoPrefHasSeed},
      {"", "", "", "20.0.0.0", "", "", "", "",
       LoadPermanentConsistencyCountryResult::kNoPrefNoSeed},

      // Invalid existing pref value.
      {"", "", "20.0.0.0", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kInvalidPrefHasSeed},
      {"", "", "20.0.0.0", "20.0.0.0", "", "", "", "",
       LoadPermanentConsistencyCountryResult::kInvalidPrefNoSeed},
      {"", "ca", "badversion", "20.0.0.0", "us", "us", "20.0.0.0", "us",
       LoadPermanentConsistencyCountryResult::kInvalidPrefHasSeed},
      {"", "ca", "badversion", "20.0.0.0", "", "", "", "",
       LoadPermanentConsistencyCountryResult::kInvalidPrefNoSeed},
  };

  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true,
      /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  for (const auto& test : test_cases) {
    auto seed_store = CreateSeedStore(local_state(), seed_file_path());
    if (!test.permanent_overridden_country_before) {
      local_state()->ClearPref(prefs::kVariationsPermanentOverriddenCountry);
    } else {
      local_state()->SetString(prefs::kVariationsPermanentOverriddenCountry,
                               test.permanent_overridden_country_before);
    }

    if (!test.permanent_consistency_country_before) {
      seed_store->ClearPermanentConsistencyCountryAndVersion();
    } else {
      seed_store->SetPermanentConsistencyCountryAndVersion(
          std::string(test.permanent_consistency_country_before),
          std::string(test.version_before));
    }

    std::string latest_country;
    if (test.latest_country_code) {
      latest_country = test.latest_country_code;
    }

    TestVariationsServiceClient variations_service_client;
    VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                    std::move(seed_store));

    base::HistogramTester histogram_tester;
    EXPECT_EQ(test.expected_country,
              field_trial_creator.LoadPermanentConsistencyCountry(
                  base::Version(test.version), latest_country))
        << test.permanent_consistency_country_before << ", "
        << test.version_before << ", " << test.latest_country_code;

    EXPECT_EQ(
        std::string(test.permanent_consistency_country_after),
        std::string(
            field_trial_creator.seed_store()->GetPermanentConsistencyCountry()))
        << test.permanent_consistency_country_before << ", "
        << test.version_before << ", " << test.latest_country_code;
    EXPECT_EQ(
        std::string(test.version_after),
        std::string(
            field_trial_creator.seed_store()->GetPermanentConsistencyVersion()))
        << test.permanent_consistency_country_before << ", "
        << test.version_before << ", " << test.latest_country_code;

    histogram_tester.ExpectUniqueSample(
        "Variations.LoadPermanentConsistencyCountryResult",
        test.expected_result, 1);
  }
}

TEST_F(FieldTrialCreatorTest, GetClientFilterableState_HardwareManufacturer) {
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  const base::Version& current_version = version_info::GetVersion();
  EXPECT_TRUE(current_version.IsValid());

  std::unique_ptr<ClientFilterableState> client_filterable_state =
      field_trial_creator.GetClientFilterableStateForVersion(current_version);
  EXPECT_EQ(client_filterable_state->hardware_manufacturer,
            ClientFilterableState::GetHardwareManufacturer());
}

#if BUILDFLAG(IS_ANDROID)
// This is a regression test for crbug/829527.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrials_LoadsCountryOnFirstRun) {
  // Simulate having received a seed in Java during First Run.
  const base::Time one_day_ago = base::Time::Now() - base::Days(1);
  auto initial_seed = std::make_unique<SeedResponse>();
  initial_seed->data = base::ToVector(
      base::as_byte_span(SerializeSeed(CreateTestSeedWithCountryFilter())));
  initial_seed->signature = kTestSeedSignature;
  initial_seed->country = kTestSeedCountry;
  initial_seed->date = one_day_ago;
  initial_seed->is_gzip_compressed = false;

  TestVariationsServiceClient variations_service_client;
  PlatformFieldTrials platform_field_trials;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  // Note: Unlike other tests, this test does not mock out the seed store, since
  // the interaction between these two classes is what's being tested.
  auto seed_store = std::make_unique<VariationsSeedStore>(
      local_state(), std::move(initial_seed),
      /*signature_verification_enabled_on_load=*/false,
      /*signature_verification_enabled_on_receive=*/false,
      std::make_unique<VariationsSafeSeedStore>(
          local_state(),
          /*seed_file_dir=*/base::FilePath(), version_info::Channel::UNKNOWN,
          /*entropy_providers=*/nullptr),
      version_info::Channel::UNKNOWN, /*seed_file_dir=*/base::FilePath());
  VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                  std::move(seed_store));

  metrics::TestEnabledStateProvider enabled_state_provider(/*consent=*/true,
                                                           /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  // Check that field trials are created from the seed. The test seed contains a
  // single study with an experiment targeting 100% of users in India. Since
  // |initial_seed| included the country code for India, this study should be
  // active.
  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials(
      /*variation_ids=*/std::vector<std::string>(),
      std::vector<base::FeatureList::FeatureOverrideInfo>(),
      std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
      &platform_field_trials, &safe_seed_manager,
      metrics_state_manager->GetLowEntropySource(),
      *metrics_state_manager->CreateEntropyProviders(
          /*enable_limited_entropy_mode=*/false)));

  EXPECT_EQ(kTestSeedExperimentName,
            base::FieldTrialList::FindFullName(kTestSeedStudyName));
}

// Tests that the hardware class is set on Android.
TEST_F(FieldTrialCreatorTest, ClientFilterableState_HardwareClass) {
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  TestVariationsServiceClient variations_service_client;
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  const base::Version& current_version = version_info::GetVersion();
  EXPECT_TRUE(current_version.IsValid());

  std::unique_ptr<ClientFilterableState> client_filterable_state =
      field_trial_creator.GetClientFilterableStateForVersion(current_version);
  EXPECT_NE(client_filterable_state->hardware_class, std::string());
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)
// Used to create a TestVariationsFieldTrialCreator with a valid unexpired seed.
std::unique_ptr<TestVariationsFieldTrialCreator>
SetUpFieldTrialCreatorWithValidSeed(
    PrefService* local_state,
    TestVariationsServiceClient* variations_service_client,
    NiceMock<MockSafeSeedManager>* safe_seed_manager,
    const base::FilePath& user_data_dir_path) {
  // Set up a valid unexpired seed.
  const base::Time now = base::Time::Now();
  const base::Time seed_fetch_time = now - base::Days(1);
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      std::make_unique<TestVariationsFieldTrialCreator>(
          local_state, variations_service_client, safe_seed_manager,
          user_data_dir_path);
  // Simulate the seed being stored.
  field_trial_creator->seed_store()->RecordLastFetchTime(seed_fetch_time);
  // Simulate a seed from an earlier (i.e. valid) milestone.
  local_state->SetInteger(prefs::kVariationsSeedMilestone, kTestSeedMilestone);
  return field_trial_creator;
}

// Verifies that a valid seed is used instead of the testing config when we
// disable it.
TEST_F(FieldTrialCreatorTest, NotSetUpFieldTrialConfig_ValidSeed) {
  // Create a field trial creator with a valid unexpired seed.
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      SetUpFieldTrialCreatorWithValidSeed(
          local_state(), &variations_service_client, &safe_seed_manager,
          user_data_dir_path());

  // Verify that |SetUpFieldTrials| uses the seed. |SetUpFieldTrials| returns
  // true if it used a seed.
  EXPECT_CALL(safe_seed_manager,
              DoSetActiveSeedState(kTestSeedSerializedData, kTestSeedSignature,
                                   kTestSeedMilestone, _, _))
      .Times(1);
  EXPECT_TRUE(field_trial_creator->SetUpFieldTrials());
  EXPECT_TRUE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that the |UnitTest| trial from the field trial testing config was
  // not registered.
  ASSERT_FALSE(base::FieldTrialList::TrialExists("UnitTest"));

  ResetVariations();
}

// Verifies that field trial testing config is used when enabled, even when
// there is a valid unexpired seed.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrialConfig_ValidSeed) {
  EnableTestingConfig();

  // Create a field trial creator with a valid unexpired seed.
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      SetUpFieldTrialCreatorWithValidSeed(
          local_state(), &variations_service_client, &safe_seed_manager,
          user_data_dir_path());

  // Verify that |SetUpFieldTrials| does not use the seed, despite it being
  // valid and unexpired. |SetUpFieldTrials| returns false if it did not use a
  // seed.
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);
  EXPECT_FALSE(field_trial_creator->SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that the |UnitTest| trial from the field trial testing config has
  // been registered, and that the group name is |Enabled|.
  ASSERT_EQ("Enabled", base::FieldTrialList::FindFullName("UnitTest"));

  // Verify the |UnitTest| trial params.
  base::FieldTrialParams params;
  ASSERT_TRUE(base::GetFieldTrialParams("UnitTest", &params));
  ASSERT_EQ(1U, params.size());
  EXPECT_EQ("1", params["x"]);

  // Verify that the |UnitTestEnabled| feature is active.
  static BASE_FEATURE(kFeature1, "UnitTestEnabled",
                      base::FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kFeature1));

  ResetVariations();
}

// Verifies that trials from the testing config and the |--force-fieldtrials|
// switch are registered when they are both used (assuming there are no
// conflicts).
TEST_F(FieldTrialCreatorTest, SetUpFieldTrialConfig_ForceFieldTrials) {
  EnableTestingConfig();

  // Simulate passing |--force-fieldtrials="UnitTest2/Enabled"|.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      ::switches::kForceFieldTrials, "UnitTest2/Enabled");
  // Simulate passing |--force-fieldtrial-params="UnitTest2.Enabled:y/1"|.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kForceFieldTrialParams, "UnitTest2.Enabled:y/1");
  // Simulate passing |--enable-features="UnitTest2Enabled<UnitTest2"|.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      ::switches::kEnableFeatures, "UnitTest2Enabled<UnitTest2");

  // Create a field trial creator with a valid unexpired seed.
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      SetUpFieldTrialCreatorWithValidSeed(
          local_state(), &variations_service_client, &safe_seed_manager,
          user_data_dir_path());

  // Verify that |SetUpFieldTrials| does not use the seed, despite it being
  // valid and unexpired. |SetUpFieldTrials| returns false if it did not use a
  // seed.
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);
  EXPECT_FALSE(field_trial_creator->SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that the |UnitTest| trial from the field trial testing config has
  // been registered, and that the group name is |Enabled|.
  ASSERT_EQ("Enabled", base::FieldTrialList::FindFullName("UnitTest"));
  // Verify that the |UnitTest2| trial from the |--force-fieldtrials| switch has
  // been registered, and that the group name is |Enabled|.
  ASSERT_EQ("Enabled", base::FieldTrialList::FindFullName("UnitTest2"));

  // Verify the |UnitTest| trial params.
  base::FieldTrialParams params;
  ASSERT_TRUE(base::GetFieldTrialParams("UnitTest", &params));
  ASSERT_EQ(1U, params.size());
  EXPECT_EQ("1", params["x"]);
  // Verify the |UnitTest2| trial params.
  base::FieldTrialParams params2;
  ASSERT_TRUE(base::GetFieldTrialParams("UnitTest2", &params2));
  ASSERT_EQ(1U, params2.size());
  EXPECT_EQ("1", params2["y"]);

  // Verify that the |UnitTestEnabled| and |UnitTestEnabled2| features are
  // active.
  static BASE_FEATURE(kFeature1, "UnitTestEnabled",
                      base::FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kFeature1));
  static BASE_FEATURE(kFeature2, "UnitTest2Enabled",
                      base::FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kFeature2));

  ResetVariations();
}

// Verifies that when field trial testing config is used, trials and groups
// specified using |--force-fieldtrials| take precedence if they specify the
// same trials but different groups.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrialConfig_ForceFieldTrialsOverride) {
  EnableTestingConfig();

  // Simulate passing |--force-fieldtrials="UnitTest/Disabled"| switch.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      ::switches::kForceFieldTrials, "UnitTest/Disabled");

  // Create a field trial creator with a valid unexpired seed.
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      SetUpFieldTrialCreatorWithValidSeed(
          local_state(), &variations_service_client, &safe_seed_manager,
          user_data_dir_path());

  // Verify that |SetUpFieldTrials| does not use the seed, despite it being
  // valid and unexpired. |SetUpFieldTrials| returns false if it did not use a
  // seed.
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);
  EXPECT_FALSE(field_trial_creator->SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that the |UnitTest| trial from the |--force-fieldtrials| switch (and
  // not from the field trial testing config) has been registered, and that the
  // group name is |Disabled|.
  ASSERT_EQ("Disabled", base::FieldTrialList::FindFullName("UnitTest"));

  // Verify that the |UnitTest| trial params from the field trial testing config
  // were not used. |GetFieldTrialParams| returns false if no parameters are
  // defined for a specified trial.
  base::FieldTrialParams params;
  ASSERT_FALSE(base::GetFieldTrialParams("UnitTest", &params));

  // Verify that the |UnitTestEnabled| feature from the testing config is not
  // active.
  static BASE_FEATURE(kFeature1, "UnitTestEnabled",
                      base::FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_FALSE(base::FeatureList::IsEnabled(kFeature1));

  ResetVariations();
}

// Verifies that when field trial testing config is used, params specified using
// |--force-fieldtrial-params| take precedence if they specify the same trial
// and group.
TEST_F(FieldTrialCreatorTest, SetUpFieldTrialConfig_ForceFieldTrialParams) {
  EnableTestingConfig();

  // Simulate passing |--force-fieldtrial-params="UnitTest.Enabled:x/2/y/2"|
  // switch.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kForceFieldTrialParams, "UnitTest.Enabled:x/2/y/2");

  // Create a field trial creator with a valid unexpired seed.
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      SetUpFieldTrialCreatorWithValidSeed(
          local_state(), &variations_service_client, &safe_seed_manager,
          user_data_dir_path());

  // Verify that |SetUpFieldTrials| does not use the seed, despite it being
  // valid and unexpired. |SetUpFieldTrials| returns false if it did not use a
  // seed.
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);
  EXPECT_FALSE(field_trial_creator->SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that the |UnitTest| trial from the field trial testing config has
  // been registered, and that the group name is |Enabled|.
  ASSERT_EQ("Enabled", base::FieldTrialList::FindFullName("UnitTest"));

  // Verify the |UnitTest| trial params, and that the
  // |--force-fieldtrial-params| took precedence over the params defined in the
  // field trial testing config.
  base::FieldTrialParams params;
  ASSERT_TRUE(base::GetFieldTrialParams("UnitTest", &params));
  ASSERT_EQ(2U, params.size());
  EXPECT_EQ("2", params["x"]);
  EXPECT_EQ("2", params["y"]);

  // Verify that the |UnitTestEnabled| feature is still active.
  static BASE_FEATURE(kFeature1, "UnitTestEnabled",
                      base::FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_TRUE(base::FeatureList::IsEnabled(kFeature1));

  ResetVariations();
}

class FieldTrialCreatorTestWithFeatures
    : public FieldTrialCreatorTest,
      public ::testing::WithParamInterface<const char*> {};

INSTANTIATE_TEST_SUITE_P(All,
                         FieldTrialCreatorTestWithFeatures,
                         ::testing::Values(::switches::kEnableFeatures,
                                           ::switches::kDisableFeatures));

// Verifies that studies from field trial testing config should be ignored
// if they enable/disable features overridden by |--enable-features| or
// |--disable-features|.
TEST_P(FieldTrialCreatorTestWithFeatures,
       SetUpFieldTrialConfig_OverrideFeatures) {
  EnableTestingConfig();

  // Simulate passing either |--enable-features="UnitTestEnabled"| or
  // |--disable-features="UnitTestEnabled"| switch.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(GetParam(),
                                                            "UnitTestEnabled");

  // Create a field trial creator with a valid unexpired seed.
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  std::unique_ptr<TestVariationsFieldTrialCreator> field_trial_creator =
      SetUpFieldTrialCreatorWithValidSeed(
          local_state(), &variations_service_client, &safe_seed_manager,
          user_data_dir_path());

  // Verify that |SetUpFieldTrials| does not use the seed, despite it being
  // valid and unexpired. |SetUpFieldTrials| returns false if it did not use a
  // seed.
  EXPECT_CALL(safe_seed_manager, DoSetActiveSeedState(_, _, _, _, _)).Times(0);
  EXPECT_FALSE(field_trial_creator->SetUpFieldTrials());
  EXPECT_FALSE(base::FieldTrialList::TrialExists(kTestSeedStudyName));

  // Verify that the |UnitTest| trial from the field trial testing config was
  // NOT registered. Even if the study |UnitTest| enables feature
  // |UnitTestEnabled|, and we pass |--enable-features="UnitTestEnabled"|, the
  // study should be disabled.
  EXPECT_FALSE(base::FieldTrialList::TrialExists("UnitTest"));

  // Verify that the |UnitTestEnabled| feature is enabled or disabled depending
  // on whether we passed it in |--enable-features| or |--disable-features|.
  static BASE_FEATURE(kFeature1, "UnitTestEnabled",
                      base::FEATURE_DISABLED_BY_DEFAULT);

  EXPECT_EQ(GetParam() == ::switches::kEnableFeatures,
            base::FeatureList::IsEnabled(kFeature1));

  ResetVariations();
}
#endif  // BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)

// Verify that a beacon file is not written when passing an empty user data
// directory path. Some platforms deliberately pass an empty path.
TEST_F(FieldTrialCreatorTest, DoNotWriteBeaconFile) {
  TestVariationsServiceClient variations_service_client;
  // Ensure that Variations Safe Mode is not triggered.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  // Pass an empty path instead of a path to the user data dir.
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      base::FilePath());

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(field_trial_creator.SetUpFieldTrials());

  EXPECT_FALSE(base::PathExists(
      user_data_dir_path().Append(metrics::kCleanExitBeaconFilename)));
  histogram_tester.ExpectTotalCount(
      "Variations.ExtendedSafeMode.BeaconFileWrite", 0);
}

struct StartupVisibilityTestParams {
  const std::string test_name;
  metrics::StartupVisibility startup_visibility;
  bool extend_safe_mode;
};

class FieldTrialCreatorTestWithStartupVisibility
    : public FieldTrialCreatorTest,
      public ::testing::WithParamInterface<StartupVisibilityTestParams> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    FieldTrialCreatorTestWithStartupVisibility,
    ::testing::Values(
        StartupVisibilityTestParams{
            .test_name = "UnknownVisibility",
            .startup_visibility = metrics::StartupVisibility::kUnknown,
            .extend_safe_mode = true},
        StartupVisibilityTestParams{
            .test_name = "BackgroundVisibility",
            .startup_visibility = metrics::StartupVisibility::kBackground,
            .extend_safe_mode = false},
        StartupVisibilityTestParams{
            .test_name = "ForegroundVisibility",
            .startup_visibility = metrics::StartupVisibility::kForeground,
            .extend_safe_mode = true}),
    [](const ::testing::TestParamInfo<StartupVisibilityTestParams>& params) {
      return params.param.test_name;
    });

// Verify that Chrome starts watching for crashes for unknown and foreground
// startup visibilities. Verify that Chrome does not start watching for crashes
// in background sessions.
TEST_P(FieldTrialCreatorTestWithStartupVisibility,
       StartupVisibilityAffectsBrowserCrashMonitoring) {
  TestVariationsServiceClient variations_service_client;
  // Ensure that Variations Safe Mode is not triggered.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  StartupVisibilityTestParams params = GetParam();
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path(), params.startup_visibility);

  ASSERT_TRUE(field_trial_creator.SetUpFieldTrials());

  // Verify that Chrome did (or did not) start watching for crashes.
  EXPECT_EQ(base::PathExists(
                user_data_dir_path().Append(metrics::kCleanExitBeaconFilename)),
            params.extend_safe_mode);
}

// Verify that the beacon file contents are as expected when Chrome starts
// watching for browser crashes before setting up field trials.
TEST_F(FieldTrialCreatorTest, WriteBeaconFile) {
  TestVariationsServiceClient variations_service_client;
  // Ensure that Variations Safe Mode is not triggered.
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(field_trial_creator.SetUpFieldTrials());

  // Verify that the beacon file was written and that the contents are correct.
  const base::FilePath variations_file_path =
      user_data_dir_path().Append(metrics::kCleanExitBeaconFilename);
  EXPECT_TRUE(base::PathExists(variations_file_path));
  std::string beacon_file_contents;
  ASSERT_TRUE(
      base::ReadFileToString(variations_file_path, &beacon_file_contents));
  EXPECT_EQ(beacon_file_contents,
            "{\"user_experience_metrics.stability.exited_cleanly\":false,"
            "\"variations_crash_streak\":0}");

  // Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Variations.ExtendedSafeMode.BeaconFileWrite", 1, 1);
}

TEST_F(FieldTrialCreatorTest, GetGoogleGroupsFromPrefsWhenPrefNotPresent) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  ASSERT_EQ(field_trial_creator.GetGoogleGroupsFromPrefs(),
            base::flat_set<uint64_t>());
}

TEST_F(FieldTrialCreatorTest, GetGoogleGroupsFromPrefsWhenEmptyDict) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Add an empty dict value for the pref.
  base::DictValue google_groups_dict;
  local_state()->SetDict(prefs::kVariationsGoogleGroups,
                         std::move(google_groups_dict));

  ASSERT_EQ(field_trial_creator.GetGoogleGroupsFromPrefs(),
            base::flat_set<uint64_t>());
}

TEST_F(FieldTrialCreatorTest,
       GetGoogleGroupsFromPrefsWhenProfileWithEmptyList) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Add an empty dict value for the pref.
  base::DictValue google_groups_dict;
  base::ListValue profile_1_groups;
  google_groups_dict.Set("Profile 1", std::move(profile_1_groups));
  local_state()->SetDict(prefs::kVariationsGoogleGroups,
                         std::move(google_groups_dict));

  ASSERT_EQ(field_trial_creator.GetGoogleGroupsFromPrefs(),
            base::flat_set<uint64_t>());
}

TEST_F(FieldTrialCreatorTest,
       GetGoogleGroupsFromPrefsWhenProfileWithNonEmptyList) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Add an empty dict value for the pref.
  base::DictValue google_groups_dict;
  base::ListValue profile_1_groups;
  profile_1_groups.Append("123");
  profile_1_groups.Append("456");
  google_groups_dict.Set("Profile 1", std::move(profile_1_groups));
  local_state()->SetDict(prefs::kVariationsGoogleGroups,
                         std::move(google_groups_dict));

  ASSERT_EQ(field_trial_creator.GetGoogleGroupsFromPrefs(),
            base::flat_set<uint64_t>({123, 456}));
}

TEST_F(FieldTrialCreatorTest,
       GetGoogleGroupsFromPrefsWhenProfileWithNonNumericString) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  // Add an empty dict value for the pref.
  base::DictValue google_groups_dict;
  base::ListValue profile_1_groups;
  profile_1_groups.Append("Alice");
  profile_1_groups.Append("Bob");
  google_groups_dict.Set("Profile 1", std::move(profile_1_groups));
  local_state()->SetDict(prefs::kVariationsGoogleGroups,
                         std::move(google_groups_dict));

  ASSERT_EQ(field_trial_creator.GetGoogleGroupsFromPrefs(),
            base::flat_set<uint64_t>());
}

TEST_F(FieldTrialCreatorTest, GetGoogleGroupsFromPrefsClearsDeletedProfiles) {
  NiceMock<MockVariationsServiceClient> variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue google_groups_dict;
  google_groups_dict.Set("Profile 1", base::ListValue().Append("123"));
  google_groups_dict.Set("Profile 2", base::ListValue().Append("456"));
  local_state()->SetDict(prefs::kVariationsGoogleGroups,
                         std::move(google_groups_dict));

  EXPECT_CALL(variations_service_client, GetAllProfilesKeys(local_state()))
      .WillOnce(Return(base::flat_set<std::string>({"Profile 2"})));
  EXPECT_EQ(field_trial_creator.GetGoogleGroupsFromPrefs(),
            base::flat_set<uint64_t>({456}));
  EXPECT_THAT(local_state()
                  ->GetDict(prefs::kVariationsGoogleGroups)
                  .FindList("Profile 1"),
              ::testing::IsNull());
}

TEST_F(FieldTrialCreatorTest, GetEnterpriseGroupsFromPrefsWhenPrefNotPresent) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  ASSERT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>());
}

TEST_F(FieldTrialCreatorTest, GetEnterpriseGroupsFromPrefsWhenEmptyDict) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue enterprise_groups_dict;
  local_state()->SetDict(enterprise_groups::kEnterpriseGroupsProfilePref,
                         std::move(enterprise_groups_dict));

  ASSERT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>());
}

TEST_F(FieldTrialCreatorTest, GetEnterpriseGroupsFromPrefsWhenEmptyLists) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue enterprise_groups_dict;
  enterprise_groups_dict.Set("Profile 1", base::ListValue());
  local_state()->SetDict(enterprise_groups::kEnterpriseGroupsProfilePref,
                         std::move(enterprise_groups_dict));
  local_state()->SetList(enterprise_groups::kEnterpriseGroupsBrowserPref,
                         base::ListValue());

  ASSERT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>());
}

TEST_F(FieldTrialCreatorTest,
       GetEnterpriseGroupsFromPrefsWhenProfileWithNonEmptyList) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue enterprise_groups_dict;
  enterprise_groups_dict.Set(
      "Profile 1", base::ListValue().Append("123").Append("experiment"));
  local_state()->SetDict(enterprise_groups::kEnterpriseGroupsProfilePref,
                         std::move(enterprise_groups_dict));

  ASSERT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>({"123", "experiment"}));
}

TEST_F(FieldTrialCreatorTest,
       GetEnterpriseGroupsFromPrefsWhenBrowserWithNonEmptyList) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  local_state()->SetList(enterprise_groups::kEnterpriseGroupsBrowserPref,
                         base::ListValue().Append("123").Append("experiment"));

  ASSERT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>({"123", "experiment"}));
}

TEST_F(FieldTrialCreatorTest,
       GetEnterpriseGroupsFromPrefsCombinesProfileAndBrowserPrefs) {
  TestVariationsServiceClient variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue enterprise_groups_dict;
  enterprise_groups_dict.Set(
      "Profile 1", base::ListValue().Append("123").Append("profiles"));
  enterprise_groups_dict.Set(
      "Profile 2", base::ListValue().Append("456").Append("profiles"));
  local_state()->SetDict(enterprise_groups::kEnterpriseGroupsProfilePref,
                         std::move(enterprise_groups_dict));
  local_state()->SetList(enterprise_groups::kEnterpriseGroupsBrowserPref,
                         base::ListValue().Append("456").Append("browser"));

  ASSERT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>({"123", "456", "browser", "profiles"}));
}

TEST_F(FieldTrialCreatorTest,
       GetEnterpriseGroupsFromPrefsClearsDeletedProfiles) {
  NiceMock<MockVariationsServiceClient> variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue enterprise_groups_dict;
  enterprise_groups_dict.Set("Profile 1", base::ListValue().Append("123"));
  enterprise_groups_dict.Set("Profile 2", base::ListValue().Append("456"));
  local_state()->SetDict(enterprise_groups::kEnterpriseGroupsProfilePref,
                         std::move(enterprise_groups_dict));

  EXPECT_CALL(variations_service_client, GetAllProfilesKeys(local_state()))
      .WillOnce(Return(base::flat_set<std::string>({"Profile 2"})));
  EXPECT_EQ(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
            base::flat_set<std::string>({"456"}));
  EXPECT_THAT(local_state()
                  ->GetDict(enterprise_groups::kEnterpriseGroupsProfilePref)
                  .FindList("Profile 1"),
              ::testing::IsNull());
}

TEST_F(FieldTrialCreatorTest,
       GetEnterpriseGroupsFromPrefsReturnsEmptyForUnsupportedPlatform) {
  TestVariationsServiceClientWithoutEnterpriseSupport variations_service_client;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  TestVariationsFieldTrialCreator field_trial_creator(
      local_state(), &variations_service_client, &safe_seed_manager,
      user_data_dir_path());

  base::DictValue enterprise_groups_dict;
  enterprise_groups_dict.Set(
      "Profile 1", base::ListValue().Append("123").Append("profiles"));
  enterprise_groups_dict.Set(
      "Profile 2", base::ListValue().Append("456").Append("profiles"));
  local_state()->SetDict(enterprise_groups::kEnterpriseGroupsProfilePref,
                         std::move(enterprise_groups_dict));
  local_state()->SetList(enterprise_groups::kEnterpriseGroupsBrowserPref,
                         base::ListValue().Append("456").Append("browser"));

  EXPECT_THAT(field_trial_creator.GetEnterpriseGroupsFromPrefs(),
              ::testing::IsEmpty());
}

struct SeedWithLimitedLayerTestParams {
  std::string test_name;
  VariationsSeed seed;
  bool apply_seed;
};

class LimitedLayerFieldTrialCreatorTest
    : public FieldTrialCreatorTest,
      public ::testing::WithParamInterface<SeedWithLimitedLayerTestParams> {};

INSTANTIATE_TEST_SUITE_P(
    ,
    LimitedLayerFieldTrialCreatorTest,
    ::testing::Values(
        SeedWithLimitedLayerTestParams{
            .test_name = "ApplySeedWithLimitedLayer",
            .seed = CreateTestSeedWithLimitedEntropyLayer(),
            .apply_seed = true},
        SeedWithLimitedLayerTestParams{
            .test_name = "RejectSeedWithExcessiveEntropyUseInLimitedLayer",
            .seed =
                CreateTestSeedWithLimitedEntropyLayerUsingExcessiveEntropy(),
            .apply_seed = false}),
    [](const ::testing::TestParamInfo<SeedWithLimitedLayerTestParams>& info) {
      return info.param.test_name;
    });

TEST_P(LimitedLayerFieldTrialCreatorTest, SetUpFieldTrials) {
  // First, do some seed-related setup.
  SeedWithLimitedLayerTestParams params = GetParam();
  SetUpLatestSeedAndEmptySignature(params.seed);

  // Second, create a real VariationsFieldTrialCreator.
  TestVariationsServiceClient variations_service_client;
  std::unique_ptr<VariationsSeedStore> seed_store =
      CreateSeedStore(local_state(), seed_file_path());
  VariationsFieldTrialCreator field_trial_creator(&variations_service_client,
                                                  std::move(seed_store));

  // Third, create the FieldTrialList.
  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true,
      /*enabled=*/true);
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager =
      metrics::MetricsStateManager::Create(local_state(),
                                           &enabled_state_provider,
                                           std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  // Next, set up a few more classes before calling the function under test.
  PlatformFieldTrials platform_field_trials;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());
  base::HistogramTester histogram_tester;

  ASSERT_FALSE(base::FieldTrialList::TrialExists(kTestLimitedLayerStudyName));

  // Call the function under test.
  EXPECT_EQ(
      field_trial_creator.SetUpFieldTrials(
          /*variation_ids=*/{},
          std::vector<base::FeatureList::FeatureOverrideInfo>(),
          std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
          &platform_field_trials, &safe_seed_manager,
          metrics_state_manager->GetLowEntropySource(),
          *metrics_state_manager->CreateEntropyProviders(
              /*enable_limited_entropy_mode=*/true)),
      params.apply_seed);

  EXPECT_EQ(base::FieldTrialList::TrialExists(kTestLimitedLayerStudyName),
            params.apply_seed);

  SeedUsage expected_seed_usage =
      params.apply_seed ? SeedUsage::kRegularSeedUsed
                        : SeedUsage::kMisconfiguredRegularSeedNotUsed;
  histogram_tester.ExpectUniqueSample("Variations.SeedUsage",
                                      expected_seed_usage, 1);
}

// Test feature names prefixed with __ to avoid collision with real features.
BASE_FEATURE(kDesktopFeature, "__Desktop", base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPhoneFeature, "__Phone", base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabletFeature, "__Tablet", base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kKioskFeature, "__Kiosk", base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kMeetFeature, "__Meet", base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTVFeature, "__TV", base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAutomotiveFeature, "__Auto", base::FEATURE_DISABLED_BY_DEFAULT);

class FieldTrialCreatorFormFactorTest
    : public FieldTrialCreatorTest,
      public ::testing::WithParamInterface<Study::FormFactor> {};

constexpr Study::FormFactor kAllFormFactors[] = {
    Study::DESKTOP,     Study::PHONE, Study::TABLET,    Study::KIOSK,
    Study::MEET_DEVICE, Study::TV,    Study::AUTOMOTIVE};

// A gzipped, base64-encoded VariationsSeed that enables form-factor-specific
// features across all platforms and channels (except "unknown"). I.e. the
// __Desktop feature is enabled only on the Desktop form factor, the __Phone
// feature is enabled only on the Phone form factor, and so forth:
//
// study: {
//   name: "Auto"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__Auto" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: AUTOMOTIVE
//   }
// }
// study: {
//   name: "Desktop"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__Desktop" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: DESKTOP
//   }
// }
// study: {
//   name: "Kiosk"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__Kiosk" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: KIOSK
//   }
// }
// study: {
//   name: "Meet"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__Meet" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: MEET_DEVICE
//   }
// }
// study: {
//   name: "Phone"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__Phone" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: PHONE
//   }
// }
// study: {
//   name: "TV"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__TV" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: TV
//   }
// }
// study: {
//   name: "Tablet"
//   consistency: PERMANENT
//   experiment: {
//     name: "EnabledLaunch"
//     probability_weight: 1
//     feature_association: { enable_feature: "__Tablet" }
//   }
//   filter: {
//     channel: [CANARY, DEV, BETA, STABLE]
//     platform: [PLATFORM_WINDOWS, PLATFORM_MAC, PLATFORM_LINUX,
//                PLATFORM_CHROMEOS, PLATFORM_ANDROID, PLATFORM_IOS,
//                PLATFORM_ANDROID_WEBVIEW, PLATFORM_FUCHSIA,
//                PLATFORM_ANDROID_DESKTOP]
//     form_factor: TABLET
//   }
// }
constexpr char kFormFactorTestSeedData[] =
    "H4sIAAAAAAAC/33PS2vCQBQF4EweE72lUGYnWgm6uXtB3IQyRAnT1uIj6HKI7aBBSUQT+vfN"
    "BHeBWZ97P86B8XYZHX+qdP+/5Rnn4igEX4fheBpPebSaTNY3EbIIXF6VxYx89uF1kaeHi/r7"
    "Tqv89/RGDh2gUup4MwisgAR24KCFBG100EUPKfoIM8oE+HN1P5fFtXaGbecFulI+L4yUxRbg"
    "fWXF/VxDgzbUBV/KJjcyjp61VKo0zNKxEXF1l9WpyJWhS5MbGcI+wE52tdFrGxRcKZOdEfBY"
    "DDTRf3rOexsB6NRIc2CE7JGTZ5cHWiLSixcCAAA=";
constexpr char kFormFactorTestSeedSignature[] = "";  // Deliberately empty.

INSTANTIATE_TEST_SUITE_P(All,
                         FieldTrialCreatorFormFactorTest,
                         ::testing::ValuesIn(kAllFormFactors));

TEST_P(FieldTrialCreatorFormFactorTest, FilterByFormFactor) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kAcceptEmptySeedSignatureForTesting);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kFakeVariationsChannel,
      "dev");  // Seed supports canary, dev, beta and stable, but not "unknown".

  const auto current_form_factor = GetParam();

  // Override Local State seed prefs to use the form factor test seed constants.
  local_state()->SetString(prefs::kVariationsCompressedSeed,
                           kFormFactorTestSeedData);
  local_state()->SetString(prefs::kVariationsSeedSignature,
                           kFormFactorTestSeedSignature);
  local_state()->CommitPendingWrite();

  // Mock the variations service client to send the parameritized form factor.
  NiceMock<MockVariationsServiceClient> variations_service_client;
  ON_CALL(variations_service_client, GetCurrentFormFactor())
      .WillByDefault(Return(current_form_factor));

  // Create the other field trial creator dependencies.
  metrics::TestEnabledStateProvider enabled_state_provider(
      /*consent=*/true,
      /*enabled=*/true);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      local_state(), &enabled_state_provider, std::wstring(), base::FilePath());
  metrics_state_manager->InstantiateFieldTrialList();

  PlatformFieldTrials platform_field_trials;
  NiceMock<MockSafeSeedManager> safe_seed_manager(local_state());

  // Set up the field trials.
  VariationsFieldTrialCreator field_trial_creator{
      &variations_service_client,
      CreateSeedStore(local_state(), seed_file_path())};
  EXPECT_TRUE(field_trial_creator.SetUpFieldTrials(
      /*variation_ids=*/{},
      std::vector<base::FeatureList::FeatureOverrideInfo>(),
      std::make_unique<base::FeatureList>(), metrics_state_manager.get(),
      &platform_field_trials, &safe_seed_manager,
      metrics_state_manager->GetLowEntropySource(),
      *metrics_state_manager->CreateEntropyProviders(
          /*enable_limited_entropy_mode=*/false)));

  // Each form factor specific feature should be enabled iff the current form
  // factor matches the feature's targetted form factor.

  EXPECT_EQ(base::FeatureList::IsEnabled(kDesktopFeature),
            current_form_factor == Study::DESKTOP);

  EXPECT_EQ(base::FeatureList::IsEnabled(kPhoneFeature),
            current_form_factor == Study::PHONE);

  EXPECT_EQ(base::FeatureList::IsEnabled(kTabletFeature),
            current_form_factor == Study::TABLET);

  EXPECT_EQ(base::FeatureList::IsEnabled(kKioskFeature),
            current_form_factor == Study::KIOSK);

  EXPECT_EQ(base::FeatureList::IsEnabled(kMeetFeature),
            current_form_factor == Study::MEET_DEVICE);

  EXPECT_EQ(base::FeatureList::IsEnabled(kTVFeature),
            current_form_factor == Study::TV);

  EXPECT_EQ(base::FeatureList::IsEnabled(kAutomotiveFeature),
            current_form_factor == Study::AUTOMOTIVE);
}

}  // namespace
}  // namespace variations
