// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/metrics/aw_metrics_service_accessor.h"

#include <memory>
#include <optional>
#include <vector>

#include "android_webview/browser/metrics/aw_metrics_test_utils.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/variations/variations_associated_data.h"

namespace android_webview {

namespace {

bool HasTrial(const std::vector<variations::ActiveGroupId>& trials,
              std::string_view trial_name,
              std::string_view group_name) {
  variations::ActiveGroupId id =
      variations::MakeActiveGroupId(trial_name, group_name);
  for (const auto& trial : trials) {
    if (trial.name == id.name && trial.group == id.group) {
      return true;
    }
  }
  return false;
}

}  // namespace

class AwMetricsServiceAccessorTest : public AwMetricsTestBase {
 protected:
  variations::SyntheticTrialRegistry* GetRegistry() {
    return AwMetricsServiceClient::GetInstance()
        ->GetMetricsService()
        ->GetSyntheticTrialRegistry();
  }

  void RegisterPrefetchExternalExperiment(std::optional<int> experiment_id) {
    AwMetricsServiceAccessor::RegisterPrefetchExternalExperiment(experiment_id);
  }
};

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPrefetchExternalExperimentUpdatesCorrectly) {
  constexpr int kStudyAGroup1Id = 100;
  constexpr int kStudyAGroup2Id = 101;
  constexpr int kStudyBGroup1Id = 200;

  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params[base::NumberToString(kStudyAGroup1Id)] = "StudyA,Group1";
  params[base::NumberToString(kStudyAGroup2Id)] = "StudyA,Group2";
  params[base::NumberToString(kStudyBGroup1Id)] = "StudyB,Group1";
  feature_list.InitAndEnableFeatureWithParameters(
      variations::internal::kExternalExperimentAllowlist, params);

  RegisterPrefetchExternalExperiment(kStudyAGroup1Id);

  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyA", "Group1"));

  RegisterPrefetchExternalExperiment(kStudyBGroup1Id);

  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyA", "Group1"));
  EXPECT_TRUE(HasTrial(trials, "StudyB", "Group1"));

  RegisterPrefetchExternalExperiment(kStudyAGroup2Id);

  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyB", "Group1"));
  EXPECT_TRUE(HasTrial(trials, "StudyA", "Group2"));

  RegisterPrefetchExternalExperiment(std::nullopt);

  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyA", "Group2"));
  EXPECT_FALSE(HasTrial(trials, "StudyB", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPrefetchExternalExperimentRepeatIsNoOp) {
  constexpr int kStudyAGroup1Id = 100;
  constexpr int kStudyBGroup1Id = 200;

  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params[base::NumberToString(kStudyAGroup1Id)] = "StudyA,Group1";
  params[base::NumberToString(kStudyBGroup1Id)] = "StudyB,Group1";
  feature_list.InitAndEnableFeatureWithParameters(
      variations::internal::kExternalExperimentAllowlist, params);

  RegisterPrefetchExternalExperiment(kStudyAGroup1Id);
  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyA", "Group1"));

  // Repeating the same ID is a no-op and preserves the trial.
  RegisterPrefetchExternalExperiment(kStudyAGroup1Id);
  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyA", "Group1"));

  // Replacing with a different ID swaps cleanly.
  RegisterPrefetchExternalExperiment(kStudyBGroup1Id);
  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyA", "Group1"));
  EXPECT_TRUE(HasTrial(trials, "StudyB", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPrefetchExternalExperimentPreservesOtherExternalTrials) {
  constexpr int kOtherTrialId = 100;
  constexpr int kPrefetch1Id = 200;
  constexpr int kPrefetch2Id = 300;

  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params[base::NumberToString(kOtherTrialId)] = "StudyOther,Group1";
  params[base::NumberToString(kPrefetch1Id)] = "StudyPrefetch1,Group1";
  params[base::NumberToString(kPrefetch2Id)] = "StudyPrefetch2,Group1";
  feature_list.InitAndEnableFeatureWithParameters(
      variations::internal::kExternalExperimentAllowlist, params);

  // Register an independent external trial outside Prefetch.
  GetRegistry()->RegisterExternalExperimentsForTesting(
      {kOtherTrialId},
      variations::SyntheticTrialRegistry::kDoNotOverrideExistingIds);

  // Setting, updating, and clearing Prefetch must preserve the other trial.
  RegisterPrefetchExternalExperiment(kPrefetch1Id);
  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyOther", "Group1"));
  EXPECT_TRUE(HasTrial(trials, "StudyPrefetch1", "Group1"));

  RegisterPrefetchExternalExperiment(kPrefetch2Id);
  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyOther", "Group1"));
  EXPECT_FALSE(HasTrial(trials, "StudyPrefetch1", "Group1"));
  EXPECT_TRUE(HasTrial(trials, "StudyPrefetch2", "Group1"));

  RegisterPrefetchExternalExperiment(std::nullopt);
  trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyOther", "Group1"));
  EXPECT_FALSE(HasTrial(trials, "StudyPrefetch2", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPrefetchExternalExperimentNoOpsBeforeMetricsServiceInit) {
  constexpr int kPrefetchId = 200;

  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params[base::NumberToString(kPrefetchId)] = "StudyPrefetch,Group1";
  feature_list.InitAndEnableFeatureWithParameters(
      variations::internal::kExternalExperimentAllowlist, params);

  // Reset singleton so MetricsService is initially null.
  AwMetricsServiceClient::ClearInstanceForTesting();
  auto uninitialized_client = std::make_unique<TestMetricsServiceClient>();
  AwMetricsServiceClient* raw_client = uninitialized_client.get();
  uninitialized_client->Initialize(prefs_.get());
  AwMetricsServiceClient::SetInstance(std::move(uninitialized_client));

  ASSERT_EQ(raw_client->GetMetricsService(), nullptr);
  // Calls before MetricsService initialization are safe no-ops and do not
  // pollute cached state.
  RegisterPrefetchExternalExperiment(kPrefetchId);

  // Once MetricsService initializes, registering the same ID still succeeds.
  raw_client->PostFeatureListSetup();
  ASSERT_NE(raw_client->GetMetricsService(), nullptr);
  RegisterPrefetchExternalExperiment(kPrefetchId);

  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(trials, "StudyPrefetch", "Group1"));
}

}  // namespace android_webview
