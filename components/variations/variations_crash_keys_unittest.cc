// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/variations_crash_keys.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/crash/core/common/crash_key.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/hashing.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/variations/synthetic_trials_active_group_id_provider.h"
#include "components/variations/variations_switches.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace variations {

namespace {

std::string GetVariationsCrashKey() {
  return crash_reporter::GetCrashKeyValue("variations");
}

std::string GetNumExperimentsCrashKey() {
  return crash_reporter::GetCrashKeyValue("num-experiments");
}

std::string GetVariationsSeedVersionCrashKey() {
  return crash_reporter::GetCrashKeyValue("variations-seed-version");
}

std::string GetVariationsRuntimeFieldTrialOverridesCrashKey() {
  return crash_reporter::GetCrashKeyValue("variations-runtime-overrides");
}

std::string GetNumVariationsRuntimeFieldTrialOverridesCrashKey() {
  return crash_reporter::GetCrashKeyValue("num-variations-runtime-overrides");
}

class VariationsCrashKeysTest : public ::testing::Test {
 public:
  VariationsCrashKeysTest() {
    crash_reporter::ResetCrashKeysForTesting();
    crash_reporter::InitializeCrashKeysForTesting();
  }

  VariationsCrashKeysTest(const VariationsCrashKeysTest&) = delete;
  VariationsCrashKeysTest& operator=(const VariationsCrashKeysTest&) = delete;

  ~VariationsCrashKeysTest() override {
    SyntheticTrialsActiveGroupIdProvider::GetInstance()->ResetForTesting();
    ClearCrashKeysInstanceForTesting();
    crash_reporter::ResetCrashKeysForTesting();
  }

 private:
  base::test::TaskEnvironment task_environment_;
};

}  // namespace

TEST_F(VariationsCrashKeysTest, BasicFunctionality) {
  SyntheticTrialRegistry registry;
  registry.AddObserver(SyntheticTrialsActiveGroupIdProvider::GetInstance());

  // Start with 2 trials, one active and one not
  base::FieldTrialList::CreateFieldTrial("Trial1", "Group1")->Activate();
  base::FieldTrialList::CreateFieldTrial("Trial2", "Group2");

  InitCrashKeys();

  EXPECT_EQ("1", GetNumExperimentsCrashKey());
  EXPECT_EQ("8e7abfb0-c16397b7,", GetVariationsCrashKey());

  ExperimentListInfo info = GetExperimentListInfo();
  EXPECT_EQ(1, info.num_experiments);
  EXPECT_EQ("8e7abfb0-c16397b7,", info.experiment_list);

  // Now, active Trial2.
  EXPECT_EQ("Group2", base::FieldTrialList::FindFullName("Trial2"));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ("2", GetNumExperimentsCrashKey());
  EXPECT_EQ("8e7abfb0-c16397b7,277f2a3d-d77354d0,", GetVariationsCrashKey());
  info = GetExperimentListInfo();
  EXPECT_EQ(2, info.num_experiments);
  EXPECT_EQ("8e7abfb0-c16397b7,277f2a3d-d77354d0,", info.experiment_list);

  // Add two synthetic trials and confirm that they show up in the list.
  SyntheticTrialGroup synth_trial(
      "Trial3", "Group3", variations::SyntheticTrialAnnotationMode::kNextLog);
  registry.RegisterSyntheticFieldTrial(synth_trial);

  EXPECT_EQ("3", GetNumExperimentsCrashKey());
  EXPECT_EQ("8e7abfb0-c16397b7,277f2a3d-d77354d0,9f339c9d-746c2ad4,",
            GetVariationsCrashKey());
  info = GetExperimentListInfo();
  EXPECT_EQ(3, info.num_experiments);
  EXPECT_EQ("8e7abfb0-c16397b7,277f2a3d-d77354d0,9f339c9d-746c2ad4,",
            info.experiment_list);

  // Add another regular trial.
  base::FieldTrialList::CreateFieldTrial("Trial4", "Group4")->Activate();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ("4", GetNumExperimentsCrashKey());
  EXPECT_EQ(
      "8e7abfb0-c16397b7,277f2a3d-d77354d0,21710f4c-99b90b01,"
      "9f339c9d-746c2ad4,",
      GetVariationsCrashKey());
  info = GetExperimentListInfo();
  EXPECT_EQ(4, info.num_experiments);
  EXPECT_EQ(
      "8e7abfb0-c16397b7,277f2a3d-d77354d0,21710f4c-99b90b01,"
      "9f339c9d-746c2ad4,",
      info.experiment_list);

  // Replace synthetic trial group and add one more.
  SyntheticTrialGroup synth_trial2(
      "Trial3", "Group3_A", variations::SyntheticTrialAnnotationMode::kNextLog);
  registry.RegisterSyntheticFieldTrial(synth_trial2);
  SyntheticTrialGroup synth_trial3(
      "Trial4", "Group4", variations::SyntheticTrialAnnotationMode::kNextLog);
  registry.RegisterSyntheticFieldTrial(synth_trial3);

  EXPECT_EQ("5", GetNumExperimentsCrashKey());
  EXPECT_EQ(
      "8e7abfb0-c16397b7,277f2a3d-d77354d0,21710f4c-99b90b01,"
      "9f339c9d-3250dddc,21710f4c-99b90b01,",
      GetVariationsCrashKey());
  info = GetExperimentListInfo();
  EXPECT_EQ(5, info.num_experiments);
  EXPECT_EQ(
      "8e7abfb0-c16397b7,277f2a3d-d77354d0,21710f4c-99b90b01,"
      "9f339c9d-3250dddc,21710f4c-99b90b01,",
      info.experiment_list);
}

TEST_F(VariationsCrashKeysTest, SeedVersionFromParsedSeed) {
  SetSeedVersion("version-123");
  InitCrashKeys();
  EXPECT_EQ("version-123", GetVariationsSeedVersionCrashKey());
}

TEST_F(VariationsCrashKeysTest, SeedVersionFromCommandLineSwitch) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsSeedVersion, "version-456");
  InitCrashKeys();
  EXPECT_EQ("version-456", GetVariationsSeedVersionCrashKey());
}

TEST_F(VariationsCrashKeysTest, OverriddenFieldTrial) {
  base::FieldTrialList::CreateFieldTrial(
      "Trial1", "Group1",
      /*is_low_anonymity=*/false,
      base::FieldTrial::OverrideType::kMetricsInternals)
      ->Activate();
  base::FieldTrialList::CreateFieldTrial(
      "Trial2", "Group2",
      /*is_low_anonymity=*/false, base::FieldTrial::OverrideType::kCommandLine)
      ->Activate();

  InitCrashKeys();

  // Metrics-internals overrides get a different group variation ID, while
  // command-line overrides keep the unsuffixed group ID (crbug.com/438734773).
  EXPECT_EQ("2", GetNumExperimentsCrashKey());
  EXPECT_EQ("2a140065", HashNameAsHexString("Group1_MANUALLY_FORCED"));
  EXPECT_EQ(base::StrCat({"8e7abfb0-2a140065,", HashNameAsHexString("Trial2"),
                          "-", HashNameAsHexString("Group2"), ","}),
            GetVariationsCrashKey());
}

TEST_F(VariationsCrashKeysTest, RuntimeFieldTrialOverride) {
  InitCrashKeys();

  std::string expected_crash_key;
  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();

  // Add two runtime overrides, the second replacing the first.
  overrides->ApplyRuntimeOverrideForTesting(
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled50", base::FieldTrialParams(), nullptr),
      "");
  overrides->GetRuntimeOverride("Killswitch")->Activate();
  overrides->ApplyRuntimeOverrideForTesting(
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled100", base::FieldTrialParams(), nullptr),
      "Killswitch");
  expected_crash_key += base::StringPrintf(
      "%x-%x-%x-%x,", HashName("Killswitch"), HashName("Disabled50"), 0, 0);
  expected_crash_key +=
      base::StringPrintf("%x-%x-%x-%x,", HashName("Killswitch"),
                         HashName("Disabled100"), 0, HashName("Killswitch"));

  // Same as above, but override an actual FieldTrial.
  base::FieldTrial* overridden_trial =
      base::FieldTrialList::CreateFieldTrial("OverriddenTrial", "Group");
  overridden_trial->Activate();
  overrides->ApplyRuntimeOverrideForTesting(
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "TrialKillswitch", "Disabled50", base::FieldTrialParams(),
          overridden_trial),
      "");
  overrides->GetRuntimeOverride("TrialKillswitch")->Activate();
  overrides->ApplyRuntimeOverrideForTesting(
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "TrialKillswitch", "Disabled100", base::FieldTrialParams(),
          overridden_trial),
      "TrialKillswitch");
  expected_crash_key += base::StringPrintf(
      "%x-%x-%x-%x,", HashName("TrialKillswitch"), HashName("Disabled50"),
      HashName("OverriddenTrial"), 0);
  expected_crash_key += base::StringPrintf(
      "%x-%x-%x-%x,", HashName("TrialKillswitch"), HashName("Disabled100"),
      HashName("OverriddenTrial"), HashName("TrialKillswitch"));

  // Create a FieldTrial that will not be overridden at all.
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Trial", "Group");
  trial->Activate();

  // Verify that the full history of overrides is recorded.
  EXPECT_EQ(expected_crash_key,
            GetVariationsRuntimeFieldTrialOverridesCrashKey());
  EXPECT_EQ("4", GetNumVariationsRuntimeFieldTrialOverridesCrashKey());

  // Before activating the runtime overrides, only Trial should be reported
  // (OverriddenTrial was suppressed by TrialKillswitch).
  EXPECT_EQ("1", GetNumExperimentsCrashKey());
  EXPECT_EQ(base::StringPrintf("%x-%x,", HashName("Trial"), HashName("Group")),
            GetVariationsCrashKey());

  // Activate the overrides.
  overrides->GetRuntimeOverride("Killswitch")->Activate();
  overrides->GetRuntimeOverride("TrialKillswitch")->Activate();

  // Verify that the variations crash key reports the latest overrides. I.e.,
  // OverriddenTrial should not be reported, while Trial should be reported.
  std::string expected_variations_crash_key;
  expected_variations_crash_key +=
      base::StringPrintf("%x-%x,", HashName("Trial"), HashName("Group"));
  expected_variations_crash_key += base::StringPrintf(
      "%x-%x,", HashName("Killswitch"), HashName("Disabled100"));
  expected_variations_crash_key += base::StringPrintf(
      "%x-%x,", HashName("TrialKillswitch"), HashName("Disabled100"));
  EXPECT_EQ("3", GetNumExperimentsCrashKey());
  EXPECT_EQ(expected_variations_crash_key, GetVariationsCrashKey());

  overrides->ResetForTesting();

  RecreateCrashKeys();
  EXPECT_EQ("", GetVariationsRuntimeFieldTrialOverridesCrashKey());
  EXPECT_EQ("0", GetNumVariationsRuntimeFieldTrialOverridesCrashKey());
}

TEST_F(VariationsCrashKeysTest, RuntimeFieldTrialOverride_Truncate) {
  InitCrashKeys();

  std::string expected_crash_key;

  // Assuming a full override entry is 36 characters, this will truncate after
  // 1024 / 36 ~= 28 overrides. Register twice as much overrides, and confirm
  // that the crash key is truncated to the first 28 overrides.
  constexpr size_t kNumOverrides = 1024 / 36;
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("Trial", "Group");
  base::RuntimeFieldTrialOverrides::GetInstance()
      ->ApplyRuntimeOverrideForTesting(
          std::make_unique<base::RuntimeFieldTrialInfo>(
              "TrialKillswitch", "Disabled50", base::FieldTrialParams(), trial),
          "");
  for (size_t i = 0; i < 2 * kNumOverrides - 1; ++i) {
    base::RuntimeFieldTrialOverrides::GetInstance()
        ->ApplyRuntimeOverrideForTesting(
            std::make_unique<base::RuntimeFieldTrialInfo>(
                "TrialKillswitch", "Disabled100", base::FieldTrialParams(),
                trial),
            "TrialKillswitch");
  }

  expected_crash_key +=
      base::StringPrintf("%x-%x-%x-%x,", HashName("TrialKillswitch"),
                         HashName("Disabled50"), HashName("Trial"), 0);
  for (size_t i = 0; i < kNumOverrides - 1; ++i) {
    expected_crash_key += base::StringPrintf(
        "%x-%x-%x-%x,", HashName("TrialKillswitch"), HashName("Disabled100"),
        HashName("Trial"), HashName("TrialKillswitch"));
  }

  EXPECT_EQ(expected_crash_key,
            GetVariationsRuntimeFieldTrialOverridesCrashKey());
  EXPECT_EQ(base::NumberToString(2 * kNumOverrides),
            GetNumVariationsRuntimeFieldTrialOverridesCrashKey());
  base::RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();
}

TEST_F(VariationsCrashKeysTest,
       RuntimeFieldTrialOverride_EvictsActiveAndSuppressesLateActivation) {
  base::FieldTrial* active_trial =
      base::FieldTrialList::CreateFieldTrial("OverriddenByName", "OldGroup");
  active_trial->Activate();
  base::FieldTrial* late_trial =
      base::FieldTrialList::CreateFieldTrial("LateOverridden", "LateOldGroup");
  InitCrashKeys();

  EXPECT_EQ("1", GetNumExperimentsCrashKey());

  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();
  {
    auto batch_scope = overrides->CreateOverrideBatchForTesting();
    ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        std::make_unique<base::RuntimeFieldTrialInfo>(
            "OverrideA", "NewGroupA", base::FieldTrialParams(), active_trial)));
    ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        std::make_unique<base::RuntimeFieldTrialInfo>(
            "OverrideB", "NewGroupB", base::FieldTrialParams(), late_trial)));
  }

  // Both `OverriddenByName` (already active) and `LateOverridden` (activated
  // after the override) must stay absent from active variations crash keys.
  EXPECT_EQ("0", GetNumExperimentsCrashKey());
  EXPECT_EQ("", GetVariationsCrashKey());
  EXPECT_EQ(
      base::StringPrintf("%x-%x-%x-0,%x-%x-%x-0,", HashName("OverrideA"),
                         HashName("NewGroupA"), HashName("OverriddenByName"),
                         HashName("OverrideB"), HashName("NewGroupB"),
                         HashName("LateOverridden")),
      GetVariationsRuntimeFieldTrialOverridesCrashKey());

  late_trial->Activate();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ("0", GetNumExperimentsCrashKey());
  EXPECT_EQ("", GetVariationsCrashKey());

  overrides->ResetForTesting();
}

TEST_F(VariationsCrashKeysTest,
       RuntimeFieldTrialOverride_PureEvictionChildBatchRemovesActiveOverride) {
  InitCrashKeys();

  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();
  auto info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "EvictedOverride", "Enabled", base::FieldTrialParams(), nullptr);
  info->Activate();
  std::vector<std::unique_ptr<base::RuntimeFieldTrialInfo>> initial;
  initial.push_back(std::move(info));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      initial, {"EvictedOverride"}, {});

  EXPECT_EQ("1", GetNumExperimentsCrashKey());
  EXPECT_EQ(base::StringPrintf("%x-%x,", HashName("EvictedOverride"),
                               HashName("Enabled")),
            GetVariationsCrashKey());

  // Apply an empty cumulative child snapshot: no `OnRuntimeFieldTrialOverride`
  // fires, only `OnRuntimeFieldTrialOverridesApplied`.
  overrides->ApplyRuntimeOverridesForChildProcessForTesting({}, {}, {});
  EXPECT_EQ("0", GetNumExperimentsCrashKey());
  EXPECT_EQ("", GetVariationsCrashKey());

  overrides->ResetForTesting();
}

TEST_F(VariationsCrashKeysTest,
       RuntimeFieldTrialOverride_BatchDefersCrashKeyAndMidBatchUpdates) {
  InitCrashKeys();

  base::FieldTrial* mid_batch_trial =
      base::FieldTrialList::CreateFieldTrial("MidBatchTrial", "Group");

  base::HistogramTester histogram_tester;
  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();
  {
    auto batch_scope = overrides->CreateOverrideBatchForTesting();
    ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        std::make_unique<base::RuntimeFieldTrialInfo>(
            "BatchOverride1", "Group1", base::FieldTrialParams(), nullptr)));
    ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        std::make_unique<base::RuntimeFieldTrialInfo>(
            "BatchOverride2", "Group2", base::FieldTrialParams(), nullptr)));
    overrides->GetRuntimeOverride("BatchOverride1")->Activate();
    mid_batch_trial->Activate();
    UpdateCrashKeysWithSyntheticTrials({SyntheticTrialGroup(
        "MidBatchSynth", "SynthGroup",
        variations::SyntheticTrialAnnotationMode::kNextLog)});

    // No crash-key update or histogram sample should fire before batch exit.
    histogram_tester.ExpectTotalCount(
        "Variations.Limits.VariationKeySize.Default", 0);
    EXPECT_EQ("0", GetNumExperimentsCrashKey());
  }

  // Exiting the batch publishes once with all active overrides, regular
  // trials, and synthetic trials.
  histogram_tester.ExpectTotalCount(
      "Variations.Limits.VariationKeySize.Default", 1);
  EXPECT_EQ("3", GetNumExperimentsCrashKey());
  const std::string variations_key = GetVariationsCrashKey();
  EXPECT_NE(variations_key.find(base::StringPrintf(
                "%x-%x,", HashName("BatchOverride1"), HashName("Group1"))),
            std::string::npos);
  EXPECT_NE(variations_key.find(base::StringPrintf(
                "%x-%x,", HashName("MidBatchTrial"), HashName("Group"))),
            std::string::npos);
  EXPECT_NE(variations_key.find(base::StringPrintf(
                "%x-%x,", HashName("MidBatchSynth"), HashName("SynthGroup"))),
            std::string::npos);

  overrides->ResetForTesting();
}

TEST_F(VariationsCrashKeysTest,
       RuntimeFieldTrialOverride_EarlierObserverActivationDeferred) {
  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();

  class EarlierActivatingObserver
      : public base::RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const base::RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {}

    void OnRuntimeFieldTrialOverridesApplied() override {
      auto* info =
          base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
              "DeferredOverride");
      if (info && !info->is_active()) {
        info->Activate();
      }
    }
  };

  // Register before `InitCrashKeys()` so this observer runs before
  // `VariationsCrashKeys::OnRuntimeFieldTrialOverridesApplied()`, after
  // `IsApplyingOverrides()` has already transitioned back to false.
  EarlierActivatingObserver earlier_observer;
  base::ScopedObservation<base::RuntimeFieldTrialOverrides,
                          base::RuntimeFieldTrialOverrides::Observer>
      observation(&earlier_observer);
  observation.Observe(overrides);
  InitCrashKeys();

  base::HistogramTester histogram_tester;
  {
    auto batch_scope = overrides->CreateOverrideBatchForTesting();
    ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        std::make_unique<base::RuntimeFieldTrialInfo>(
            "DeferredOverride", "Group1", base::FieldTrialParams(), nullptr)));
  }

  // The activation fired by the earlier observer must defer to
  // `VariationsCrashKeys::OnRuntimeFieldTrialOverridesApplied()` so crash keys
  // are published only once.
  histogram_tester.ExpectTotalCount(
      "Variations.Limits.VariationKeySize.Default", 1);
  EXPECT_EQ("1", GetNumExperimentsCrashKey());
  EXPECT_EQ(base::StringPrintf("%x-%x,", HashName("DeferredOverride"),
                               HashName("Group1")),
            GetVariationsCrashKey());

  observation.Reset();
  overrides->ResetForTesting();
}

}  // namespace variations
