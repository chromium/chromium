// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/debug/runtime_mutable_features_handler_base.h"

#include <optional>
#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/hashing.h"
#include "components/variations/pref_names.h"
#include "components/variations/proto/variations_seed.pb.h"
#include "components/variations/service/test_variations_service.h"
#include "components/variations/service/variations_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {
namespace {

class MockDelegate : public RuntimeMutableFeaturesHandlerBase::Delegate {
 public:
  void ResolvePageCallback(const base::ValueView callback_id,
                           const base::ValueView response) override {
    is_callback_resolved_ = true;
    last_response_ = response.ToValue();
  }

  void Reset() {
    is_callback_resolved_ = false;
    last_response_.reset();
  }

  bool is_callback_resolved_ = false;
  std::optional<base::Value> last_response_;
};

class MockVariationsService : public variations::TestVariationsService {
 public:
  MockVariationsService(PrefService* prefs,
                        metrics::MetricsStateManager* state_manager)
      : variations::TestVariationsService(prefs, state_manager) {}

  void SimulateAndApplyRuntimeMutableChanges(
      variations::VariationsSeed seed) override {
    called_simulate_ = true;
  }

  bool called_simulate_ = false;
};

base::Value MakeSeedBlob() {
  variations::VariationsSeed seed;
  seed.set_serial_number("123");
  std::string seed_str;
  seed.SerializeToString(&seed_str);
  return base::Value(std::vector<uint8_t>(seed_str.begin(), seed_str.end()));
}

class RuntimeMutableFeaturesHandlerBaseTest : public testing::Test {
 protected:
  RuntimeMutableFeaturesHandlerBaseTest() {
    variations::TestVariationsService::RegisterPrefs(prefs_.registry());

    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        &prefs_, &enabled_state_provider_, std::wstring(), base::FilePath());
    variations_service_ = std::make_unique<MockVariationsService>(
        &prefs_, metrics_state_manager_.get());
    handler_ = std::make_unique<RuntimeMutableFeaturesHandlerBase>(
        &delegate_, variations_service_.get(), /*show_names=*/true,
        /*can_modify=*/true);
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  metrics::TestEnabledStateProvider enabled_state_provider_{false, false};
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  MockDelegate delegate_;
  std::unique_ptr<MockVariationsService> variations_service_;
  std::unique_ptr<RuntimeMutableFeaturesHandlerBase> handler_;
};

TEST_F(RuntimeMutableFeaturesHandlerBaseTest, UploadSeed) {
  handler_->HandleUploadSeed(base::Value("callback_id"), MakeSeedBlob());

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_TRUE(variations_service_->called_simulate_);
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest, UploadSeedRejectedWhenReadOnly) {
  RuntimeMutableFeaturesHandlerBase read_only_handler(
      &delegate_, variations_service_.get(), /*show_names=*/true,
      /*can_modify=*/false);
  read_only_handler.HandleUploadSeed(base::Value("callback_id"),
                                     MakeSeedBlob());

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->called_simulate_);
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       UploadSeedRejectedWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      variations::kVariationsRuntimeMutability);

  handler_->HandleUploadSeed(base::Value("callback_id"), MakeSeedBlob());

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->called_simulate_);
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       UploadSeedRejectedWhenPolicyRestricted) {
  prefs_.SetInteger(
      variations::prefs::kVariationsRestrictionsByPolicy,
      static_cast<int>(variations::RestrictionPolicy::CRITICAL_ONLY));

  handler_->HandleUploadSeed(base::Value("callback_id"), MakeSeedBlob());

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->called_simulate_);
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       UploadSeedHandlesInvalidArgGracefully) {
  handler_->HandleUploadSeed(base::Value("callback_id"),
                             base::Value("not-a-blob"));

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->called_simulate_);
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       SetSeedFetchingPausedRejectedWhenReadOnly) {
  RuntimeMutableFeaturesHandlerBase read_only_handler(
      &delegate_, variations_service_.get(), /*show_names=*/true,
      /*can_modify=*/false);
  EXPECT_FALSE(variations_service_->IsSeedFetchingPaused());

  read_only_handler.HandleSetSeedFetchingPaused(base::Value("callback_id"),
                                                /*paused=*/true);

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->IsSeedFetchingPaused());
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       SetSeedFetchingPausedRejectedWhenPolicyRestricted) {
  prefs_.SetInteger(
      variations::prefs::kVariationsRestrictionsByPolicy,
      static_cast<int>(variations::RestrictionPolicy::CRITICAL_ONLY));

  handler_->HandleSetSeedFetchingPaused(base::Value("callback_id"),
                                        /*paused=*/true);

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->IsSeedFetchingPaused());
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       SetSeedFetchingPausedRejectedWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      variations::kVariationsRuntimeMutability);

  handler_->HandleSetSeedFetchingPaused(base::Value("callback_id"),
                                        /*paused=*/true);

  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->IsSeedFetchingPaused());
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       SetSeedFetchingPausedAllowedWhenModifiable) {
  EXPECT_FALSE(variations_service_->IsSeedFetchingPaused());

  handler_->HandleSetSeedFetchingPaused(base::Value("callback_id"),
                                        /*paused=*/true);
  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_TRUE(variations_service_->IsSeedFetchingPaused());

  // Unpausing must not crash even when seed fetching is disabled in tests.
  delegate_.Reset();
  handler_->HandleSetSeedFetchingPaused(base::Value("callback_id"),
                                        /*paused=*/false);
  EXPECT_TRUE(delegate_.is_callback_resolved_);
  EXPECT_FALSE(variations_service_->IsSeedFetchingPaused());
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       NullVariationsServiceHandledGracefully) {
  RuntimeMutableFeaturesHandlerBase handler_without_service(
      &delegate_, nullptr, /*show_names=*/true, /*can_modify=*/true);

  handler_without_service.HandleIsSeedFetchingPaused(base::Value("cb-1"));
  EXPECT_TRUE(delegate_.is_callback_resolved_);
  ASSERT_TRUE(delegate_.last_response_.has_value());
  EXPECT_EQ(delegate_.last_response_->GetIfBool(), std::optional<bool>(false));

  delegate_.Reset();
  handler_without_service.HandleSetSeedFetchingPaused(base::Value("cb-2"),
                                                      /*paused=*/true);
  EXPECT_TRUE(delegate_.is_callback_resolved_);
}

TEST_F(RuntimeMutableFeaturesHandlerBaseTest,
       FetchRuntimeMutableFeaturesRespectsShowNames) {
  static BASE_RUNTIME_MUTABLE_FEATURE(kTestRuntimeMutableFeature,
                                      base::FEATURE_DISABLED_BY_DEFAULT);

  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("TestTrial", "TestGroup");
  ASSERT_TRUE(trial);

  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->EnableRuntimeMutability(kTestRuntimeMutableFeature,
                                        base::DoNothing());
  feature_list->RegisterFieldTrialOverride(
      kTestRuntimeMutableFeature.name,
      base::FeatureList::OVERRIDE_ENABLE_FEATURE, trial);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  auto find_test_feature_entry = [&]() -> const base::DictValue* {
    if (!delegate_.last_response_.has_value() ||
        !delegate_.last_response_->is_list()) {
      return nullptr;
    }
    for (const base::Value& item : delegate_.last_response_->GetList()) {
      if (item.is_dict() && *item.GetDict().FindString("name") ==
                                kTestRuntimeMutableFeature.name) {
        return &item.GetDict();
      }
    }
    return nullptr;
  };

  // When show_names is false, trial and group names must be hashed.
  RuntimeMutableFeaturesHandlerBase hashed_handler(
      &delegate_, variations_service_.get(), /*show_names=*/false,
      /*can_modify=*/true);
  hashed_handler.HandleFetchRuntimeMutableFeatures(base::Value("cb-hashed"));
  const base::DictValue* entry = find_test_feature_entry();
  ASSERT_TRUE(entry);
  EXPECT_EQ(*entry->FindString("fieldTrial"),
            base::StrCat({"#", variations::HashNameAsHexString("TestTrial")}));
  EXPECT_EQ(*entry->FindString("fieldTrialGroup"),
            base::StrCat({"#", variations::HashNameAsHexString("TestGroup")}));

  // When show_names is true, plaintext trial and group names are returned.
  delegate_.Reset();
  handler_->HandleFetchRuntimeMutableFeatures(base::Value("cb-plain"));
  entry = find_test_feature_entry();
  ASSERT_TRUE(entry);
  EXPECT_EQ(*entry->FindString("fieldTrial"), "TestTrial");
  EXPECT_EQ(*entry->FindString("fieldTrialGroup"), "TestGroup");
}

}  // namespace
}  // namespace metrics
