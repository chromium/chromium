// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/metrics/aw_metrics_service_accessor.h"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "android_webview/browser/metrics/aw_metrics_test_utils.h"
#include "android_webview/common/aw_features.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "components/metrics/field_trials_provider.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/variations/variations_associated_data.h"
#include "third_party/metrics_proto/system_profile.pb.h"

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

bool HasFieldTrialInSystemProfile(variations::SyntheticTrialRegistry* registry,
                                  base::TimeTicks log_creation_time,
                                  std::string_view trial_name,
                                  std::string_view group_name) {
  variations::FieldTrialsProvider provider(registry, /*suffix=*/"");
  metrics::SystemProfileProto system_profile;
  provider.ProvideSystemProfileMetricsWithLogCreationTime(log_creation_time,
                                                          &system_profile);
  variations::ActiveGroupId id =
      variations::MakeActiveGroupId(trial_name, group_name);
  for (const auto& trial : system_profile.field_trial()) {
    if (trial.name_id() == id.name && trial.group_id() == id.group) {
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

  void RegisterPreStartupExternalExperiments(
      const std::vector<int>& experiment_ids) {
    AwMetricsServiceAccessor::RegisterPreStartupExternalExperiments(
        experiment_ids);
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
       RegisterPreStartupExternalExperimentsApplyAtStartupDisabledByDefault) {
  constexpr int kStudyAGroup1Id = 100;

  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params[base::NumberToString(kStudyAGroup1Id)] = "StudyA,Group1";
  feature_list.InitAndEnableFeatureWithParameters(
      variations::internal::kExternalExperimentAllowlist, params);

  RegisterPreStartupExternalExperiments({kStudyAGroup1Id});

  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyA", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPreStartupExternalExperimentsApplyAtStartupExplicitFalseBlocks) {
  constexpr int kStudyAGroup1Id = 100;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{variations::internal::kExternalExperimentAllowlist,
        {{base::NumberToString(kStudyAGroup1Id), "StudyA,Group1"}}},
       {features::kWebViewSyntheticTrialsApi, {{"apply_at_startup", "false"}}}},
      {});

  RegisterPreStartupExternalExperiments({kStudyAGroup1Id});

  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyA", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPreStartupExternalExperimentsKillSwitchDisabled) {
  constexpr int kStudyAGroup1Id = 100;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{variations::internal::kExternalExperimentAllowlist,
        {{base::NumberToString(kStudyAGroup1Id), "StudyA,Group1"}}}},
      {features::kWebViewSyntheticTrialsApi});

  RegisterPreStartupExternalExperiments({kStudyAGroup1Id});

  std::vector<variations::ActiveGroupId> trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_FALSE(HasTrial(trials, "StudyA", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPreStartupExternalExperimentsUsesCurrentLog) {
  constexpr int kStudyAGroup1Id = 100;
  constexpr int kStudyAGroup2Id = 101;
  constexpr int kStudyBGroup1Id = 200;
  constexpr int kUnknownId = 999;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{variations::internal::kExternalExperimentAllowlist,
        {{base::NumberToString(kStudyAGroup1Id), "StudyA,Group1"},
         {base::NumberToString(kStudyAGroup2Id), "StudyA,Group2"},
         {base::NumberToString(kStudyBGroup1Id), "StudyB,Group1"}}},
       {features::kWebViewSyntheticTrialsApi, {{"apply_at_startup", "true"}}}},
      {});

  // Simulate an open metrics log whose creation time precedes registration.
  base::TimeTicks open_log_time = base::TimeTicks::Now() - base::Seconds(1);

  // Empty list is a safe no-op.
  RegisterPreStartupExternalExperiments({});
  EXPECT_FALSE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                            "StudyA", "Group1"));

  // Register first ID: must use kCurrentLog so it appears in the already-open
  // log.
  RegisterPreStartupExternalExperiments({kStudyAGroup1Id});
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyA", "Group1"));
  EXPECT_FALSE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                            "StudyB", "Group1"));

  // Subsequent calls are additive; repeated, unknown, and conflicting
  // same-study IDs do not drop or override active trials.
  RegisterPreStartupExternalExperiments(
      {kStudyAGroup1Id, kUnknownId, kStudyBGroup1Id, kStudyAGroup2Id});
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyA", "Group1"));
  EXPECT_FALSE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                            "StudyA", "Group2"));
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyB", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPreStartupExternalExperimentsCoexistsWithPrefetch) {
  constexpr int kApiGroup1Id = 100;
  constexpr int kApiGroup2Id = 101;
  constexpr int kPrefetch1Id = 200;
  constexpr int kPrefetch2Id = 300;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{variations::internal::kExternalExperimentAllowlist,
        {{base::NumberToString(kApiGroup1Id), "StudyApi,Group1"},
         {base::NumberToString(kApiGroup2Id), "StudyApi,Group2"},
         {base::NumberToString(kPrefetch1Id), "StudyPrefetch1,Group1"},
         {base::NumberToString(kPrefetch2Id), "StudyPrefetch2,Group1"}}},
       {features::kWebViewSyntheticTrialsApi, {{"apply_at_startup", "true"}}}},
      {});

  base::TimeTicks open_log_time = base::TimeTicks::Now() - base::Seconds(1);

  // API registers StudyApi/Group1 with kCurrentLog.
  RegisterPreStartupExternalExperiments({kApiGroup1Id});

  // Prefetch sets StudyPrefetch1 (kNextLog), switches to StudyPrefetch2
  // (kNextLog), then attempts conflicting StudyApi/Group2 before clearing.
  RegisterPrefetchExternalExperiment(kPrefetch1Id);
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));
  EXPECT_FALSE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                            "StudyPrefetch1", "Group1"));
  std::vector<variations::ActiveGroupId> next_trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyApi", "Group1"));
  EXPECT_TRUE(HasTrial(next_trials, "StudyPrefetch1", "Group1"));

  RegisterPrefetchExternalExperiment(kPrefetch2Id);
  next_trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyApi", "Group1"));
  EXPECT_FALSE(HasTrial(next_trials, "StudyPrefetch1", "Group1"));
  EXPECT_TRUE(HasTrial(next_trials, "StudyPrefetch2", "Group1"));

  // Attempting another group for StudyApi must not drop or replace API's trial.
  RegisterPrefetchExternalExperiment(kApiGroup2Id);
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));
  EXPECT_FALSE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                            "StudyApi", "Group2"));
  next_trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyApi", "Group1"));
  EXPECT_FALSE(HasTrial(next_trials, "StudyApi", "Group2"));
  EXPECT_FALSE(HasTrial(next_trials, "StudyPrefetch2", "Group1"));

  // Clearing Prefetch must leave API's StudyApi/Group1 untouched in
  // kCurrentLog.
  RegisterPrefetchExternalExperiment(std::nullopt);
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));
  next_trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyApi", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPrefetchExternalExperimentDoesNotUnregisterPreStartupId) {
  constexpr int kApiId = 100;
  constexpr int kPrefetchId = 200;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{variations::internal::kExternalExperimentAllowlist,
        {{base::NumberToString(kApiId), "StudyApi,Group1"},
         {base::NumberToString(kPrefetchId), "StudyPrefetch,Group1"}}},
       {features::kWebViewSyntheticTrialsApi, {{"apply_at_startup", "true"}}}},
      {});

  base::TimeTicks open_log_time = base::TimeTicks::Now() - base::Seconds(1);

  RegisterPreStartupExternalExperiments({kApiId});
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));

  // Even if Prefetch attempts to track the same ID and later swaps or clears,
  // the pre-startup trial must remain untouched in kCurrentLog.
  RegisterPrefetchExternalExperiment(kApiId);
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));

  RegisterPrefetchExternalExperiment(kPrefetchId);
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));
  std::vector<variations::ActiveGroupId> next_trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyApi", "Group1"));
  EXPECT_TRUE(HasTrial(next_trials, "StudyPrefetch", "Group1"));

  RegisterPrefetchExternalExperiment(std::nullopt);
  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyApi", "Group1"));
  next_trials = GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyApi", "Group1"));
  EXPECT_FALSE(HasTrial(next_trials, "StudyPrefetch", "Group1"));
}

TEST_F(AwMetricsServiceAccessorTest,
       RegisterPreStartupExternalExperimentsNoOpsBeforeMetricsServiceInit) {
  constexpr int kAfterInitId = 100;
  constexpr int kPrefetchId = 200;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{variations::internal::kExternalExperimentAllowlist,
        {{base::NumberToString(kAfterInitId), "StudyAfterInit,Group1"},
         {base::NumberToString(kPrefetchId), "StudyPrefetch,Group1"}}},
       {features::kWebViewSyntheticTrialsApi, {{"apply_at_startup", "true"}}}},
      {});

  // Reset singleton so MetricsService is initially null.
  AwMetricsServiceClient::ClearInstanceForTesting();
  auto uninitialized_client = std::make_unique<TestMetricsServiceClient>();
  AwMetricsServiceClient* raw_client = uninitialized_client.get();
  uninitialized_client->Initialize(prefs_.get());
  AwMetricsServiceClient::SetInstance(std::move(uninitialized_client));

  ASSERT_EQ(raw_client->GetMetricsService(), nullptr);
  // Calls before MetricsService initialization are safe no-ops and do not
  // pollute cached state.
  RegisterPreStartupExternalExperiments({kAfterInitId});
  RegisterPrefetchExternalExperiment(kPrefetchId);

  // Once MetricsService initializes, registering both still succeeds.
  raw_client->PostFeatureListSetup();
  ASSERT_NE(raw_client->GetMetricsService(), nullptr);
  base::TimeTicks open_log_time = base::TimeTicks::Now() - base::Seconds(1);
  RegisterPreStartupExternalExperiments({kAfterInitId});
  RegisterPrefetchExternalExperiment(kPrefetchId);

  EXPECT_TRUE(HasFieldTrialInSystemProfile(GetRegistry(), open_log_time,
                                           "StudyAfterInit", "Group1"));
  std::vector<variations::ActiveGroupId> next_trials =
      GetRegistry()->GetCurrentSyntheticFieldTrialsForTest();
  EXPECT_TRUE(HasTrial(next_trials, "StudyAfterInit", "Group1"));
  EXPECT_TRUE(HasTrial(next_trials, "StudyPrefetch", "Group1"));
}

}  // namespace android_webview
