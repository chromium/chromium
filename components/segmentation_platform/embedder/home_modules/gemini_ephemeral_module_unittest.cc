// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/embedder/home_modules/gemini_ephemeral_module.h"

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/stack_allocated.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/prefs/testing_pref_service.h"
#include "components/segmentation_platform/embedder/home_modules/card_selection_signals.h"
#include "components/segmentation_platform/embedder/home_modules/constants.h"
#include "components/segmentation_platform/embedder/home_modules/test_utils.h"
#include "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#include "components/segmentation_platform/public/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace segmentation_platform::home_modules {

namespace {

// Returns the baseline signal values representing a fully eligible user.
std::map<SignalKey, float> EligibleSignalMap() {
  return {
      {segmentation_platform::kGeminiLocationEligible, 1.0f},
      {segmentation_platform::kGeminiAccountAndPolicyEligible, 1.0f},
      {segmentation_platform::kGeminiNotUsedRecently, 1.0f},
      {segmentation_platform::kAIModeNotUsedRecently, 1.0f},
      {segmentation_platform::kIsNewUser, 0.0f},
  };
}

// Maps `signal_values` onto the exact input order of `card->GetInputs()` so
// tests can use `CreateAllCardSignals()` without relying on positional
// string-value sort order.
std::vector<float> OrderedSignalValues(
    GeminiEphemeralModule* card,
    const std::map<SignalKey, float>& signal_values) {
  STACK_ALLOCATED_IGNORE("https://crbug.com/350256130")
  std::map<SignalKey, FeatureQuery> inputs = card->GetInputs();
  std::vector<float> ordered_values;
  ordered_values.reserve(inputs.size());
  for (const auto& [key, query] : inputs) {
    auto it = signal_values.find(key);
    ordered_values.push_back(it != signal_values.end() ? it->second : 0.0f);
  }
  return ordered_values;
}

}  // namespace

class GeminiEphemeralModuleTest : public testing::Test {
 public:
  GeminiEphemeralModuleTest() = default;
  ~GeminiEphemeralModuleTest() override = default;

  void SetUp() override {
    Test::SetUp();

    GeminiEphemeralModule::RegisterProfilePrefs(pref_service_.registry());

    scoped_feature_list_.InitWithFeatures(
        {features::kSegmentationPlatformEphemeralCardRanker,
         features::kMagicStackGeminiTipIos},
        {});
  }

  void TearDown() override { Test::TearDown(); }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  TestingPrefServiceSimple pref_service_;
};

// Tests that valid module labels are identified correctly.
TEST_F(GeminiEphemeralModuleTest, ValidModuleLabelsAreIdentifiedCorrectly) {
  EXPECT_TRUE(GeminiEphemeralModule::IsModuleLabel(kGeminiEphemeralModule));
}

// Tests that invalid module labels are rejected.
TEST_F(GeminiEphemeralModuleTest, InvalidModuleLabelsAreIdentifiedCorrectly) {
  EXPECT_FALSE(GeminiEphemeralModule::IsModuleLabel("some_other_label"));
}

// Tests that `OutputLabels()` returns `kGeminiEphemeralModule`.
TEST_F(GeminiEphemeralModuleTest, OutputLabelsReturnsExpectedLabels) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  std::vector<std::string> labels = ephemeral_module->OutputLabels();
  ASSERT_EQ(labels.size(), 1u);
  EXPECT_EQ(labels.front(), kGeminiEphemeralModule);
}

// Tests that `GetInputs()` registers all 5 required and disqualifying signals.
TEST_F(GeminiEphemeralModuleTest, GetInputsReturnsExpectedInputs) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  STACK_ALLOCATED_IGNORE("https://crbug.com/350256130")
  std::map<SignalKey, FeatureQuery> inputs = ephemeral_module->GetInputs();
  EXPECT_EQ(inputs.size(), 5u);
  EXPECT_NE(inputs.find(segmentation_platform::kIsNewUser), inputs.end());
  EXPECT_NE(inputs.find(segmentation_platform::kGeminiLocationEligible),
            inputs.end());
  EXPECT_NE(inputs.find(segmentation_platform::kGeminiAccountAndPolicyEligible),
            inputs.end());
  EXPECT_NE(inputs.find(segmentation_platform::kGeminiNotUsedRecently),
            inputs.end());
  EXPECT_NE(inputs.find(segmentation_platform::kAIModeNotUsedRecently),
            inputs.end());
}

// Tests that `IsEnabled()` returns false when `kMagicStackGeminiTipIos` is off.
TEST_F(GeminiEphemeralModuleTest, IsEnabledReturnsFalseWhenFeatureDisabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures(
      {features::kSegmentationPlatformEphemeralCardRanker},
      {features::kMagicStackGeminiTipIos});

  EXPECT_FALSE(GeminiEphemeralModule::IsEnabled(&pref_service_));
}

// Tests that `ComputeCardResult()` returns `kTop` when all 4 required signals
// are `1.0` and `kIsNewUser` is `0.0`.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultShowsModuleWhenAllRequiredSignalsArePresent) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  AllCardSignals signals = CreateAllCardSignals(
      ephemeral_module.get(),
      OrderedSignalValues(ephemeral_module.get(), EligibleSignalMap()));
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);
  CardSelectionInfo::ShowResult result =
      ephemeral_module->ComputeCardResult(selection_signals);
  EXPECT_EQ(EphemeralHomeModuleRank::kTop, result.position);
  EXPECT_EQ(kGeminiEphemeralModule, result.result_label);
}

// Tests that `ComputeCardResult()` returns `kNotShown` when any required signal
// evaluates to `0.0`.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultDoesNotShowModuleWhenRequiredSignalIsZero) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  const std::array<std::string_view, 4> required_signals = {
      segmentation_platform::kGeminiLocationEligible,
      segmentation_platform::kGeminiAccountAndPolicyEligible,
      segmentation_platform::kGeminiNotUsedRecently,
      segmentation_platform::kAIModeNotUsedRecently,
  };

  for (std::string_view key : required_signals) {
    SCOPED_TRACE(std::string("zero_signal=") + std::string(key));
    std::map<SignalKey, float> signal_map = EligibleSignalMap();
    signal_map[std::string(key)] = 0.0f;
    AllCardSignals signals = CreateAllCardSignals(
        ephemeral_module.get(),
        OrderedSignalValues(ephemeral_module.get(), signal_map));
    CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);
    CardSelectionInfo::ShowResult result =
        ephemeral_module->ComputeCardResult(selection_signals);
    EXPECT_EQ(EphemeralHomeModuleRank::kNotShown, result.position);
  }
}

// Tests that `ComputeCardResult()` returns `kNotShown` when any required signal
// is missing from `CardSelectionSignals`.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultDoesNotShowModuleWhenRequiredSignalIsMissing) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  const std::array<std::string_view, 4> required_signals = {
      segmentation_platform::kGeminiLocationEligible,
      segmentation_platform::kGeminiAccountAndPolicyEligible,
      segmentation_platform::kGeminiNotUsedRecently,
      segmentation_platform::kAIModeNotUsedRecently,
  };

  for (std::string_view key : required_signals) {
    SCOPED_TRACE(std::string("missing_signal=") + std::string(key));
    AllCardSignals signals = CreateAllCardSignals(
        ephemeral_module.get(),
        OrderedSignalValues(ephemeral_module.get(), EligibleSignalMap()));
    signals.signal_map_[kGeminiEphemeralModule].erase(std::string(key));
    CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);
    CardSelectionInfo::ShowResult result =
        ephemeral_module->ComputeCardResult(selection_signals);
    EXPECT_EQ(EphemeralHomeModuleRank::kNotShown, result.position);
  }
}

// Tests that `ComputeCardResult()` returns `kNotShown` when `kIsNewUser` is
// `1.0`, even if all required signals are `1.0`.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultDoesNotShowModuleWhenUserIsNew) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  std::map<SignalKey, float> signal_map = EligibleSignalMap();
  signal_map[segmentation_platform::kIsNewUser] = 1.0f;
  AllCardSignals signals = CreateAllCardSignals(
      ephemeral_module.get(),
      OrderedSignalValues(ephemeral_module.get(), signal_map));
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);
  CardSelectionInfo::ShowResult result =
      ephemeral_module->ComputeCardResult(selection_signals);
  EXPECT_EQ(EphemeralHomeModuleRank::kNotShown, result.position);
}

// Tests that `ComputeCardResult()` fails closed (`kNotShown`) when `kIsNewUser`
// is missing from `CardSelectionSignals`.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultDoesNotShowModuleWhenDisqualifyingSignalIsMissing) {
  auto ephemeral_module =
      std::make_unique<GeminiEphemeralModule>(&pref_service_);
  AllCardSignals signals = CreateAllCardSignals(
      ephemeral_module.get(),
      OrderedSignalValues(ephemeral_module.get(), EligibleSignalMap()));
  signals.signal_map_[kGeminiEphemeralModule].erase(
      segmentation_platform::kIsNewUser);
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);
  CardSelectionInfo::ShowResult result =
      ephemeral_module->ComputeCardResult(selection_signals);
  EXPECT_EQ(EphemeralHomeModuleRank::kNotShown, result.position);
}

// Tests that `IsEnabled()` returns false after `OnInteract()` even before the
// impression cap is reached.
TEST_F(GeminiEphemeralModuleTest, IsEnabledReturnsFalseAfterInteraction) {
  auto card = std::make_unique<GeminiEphemeralModule>(&pref_service_);
  EXPECT_TRUE(GeminiEphemeralModule::IsEnabled(&pref_service_));

  card->OnInteract(&pref_service_, nullptr);

  EXPECT_FALSE(GeminiEphemeralModule::IsEnabled(&pref_service_));
}

// Tests that `ComputeCardResult()` stops showing the module within the same
// session once `kTipsEphemeralCardModuleMaxImpressionCount` is reached via
// `OnShow()`.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultDoesNotShowModuleWhenImpressionLimitReached) {
  auto card = std::make_unique<GeminiEphemeralModule>(&pref_service_);
  AllCardSignals signals = CreateAllCardSignals(
      card.get(), OrderedSignalValues(card.get(), EligibleSignalMap()));
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);

  for (int i = 0; i < kTipsEphemeralCardModuleMaxImpressionCount; ++i) {
    SCOPED_TRACE(testing::Message() << "impression_count=" << i);
    EXPECT_EQ(EphemeralHomeModuleRank::kTop,
              card->ComputeCardResult(selection_signals).position);
    card->OnShow(&pref_service_, nullptr);
  }
  EXPECT_EQ(EphemeralHomeModuleRank::kNotShown,
            card->ComputeCardResult(selection_signals).position);
}

// Tests that `IsEnabled()` returns true while below the impression cap (0, 1,
// and 2 impressions) and false once
// `kTipsEphemeralCardModuleMaxImpressionCount` is reached via `OnShow()`.
TEST_F(GeminiEphemeralModuleTest,
       IsEnabledReturnsFalseWhenImpressionLimitReached) {
  auto card = std::make_unique<GeminiEphemeralModule>(&pref_service_);
  for (int i = 0; i < kTipsEphemeralCardModuleMaxImpressionCount; ++i) {
    SCOPED_TRACE(testing::Message() << "impression_count=" << i);
    EXPECT_TRUE(GeminiEphemeralModule::IsEnabled(&pref_service_));
    card->OnShow(&pref_service_, nullptr);
  }
  EXPECT_FALSE(GeminiEphemeralModule::IsEnabled(&pref_service_));
}

// Tests that `OnInteract()` prevents the module from being shown again.
TEST_F(GeminiEphemeralModuleTest,
       ComputeCardResultDoesNotShowModuleAfterInteraction) {
  auto card = std::make_unique<GeminiEphemeralModule>(&pref_service_);
  AllCardSignals signals = CreateAllCardSignals(
      card.get(), OrderedSignalValues(card.get(), EligibleSignalMap()));
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);

  CardSelectionInfo::ShowResult result =
      card->ComputeCardResult(selection_signals);
  EXPECT_EQ(EphemeralHomeModuleRank::kTop, result.position);

  card->OnInteract(&pref_service_, nullptr);

  result = card->ComputeCardResult(selection_signals);
  EXPECT_EQ(EphemeralHomeModuleRank::kNotShown, result.position);
}

// Tests that `ClearProfilePrefs()` resets both impression counter and
// interaction state.
TEST_F(GeminiEphemeralModuleTest, ClearProfilePrefsResetsState) {
  auto card = std::make_unique<GeminiEphemeralModule>(&pref_service_);
  for (int i = 0; i < kTipsEphemeralCardModuleMaxImpressionCount; ++i) {
    card->OnShow(&pref_service_, nullptr);
  }
  card->OnInteract(&pref_service_, nullptr);

  AllCardSignals signals = CreateAllCardSignals(
      card.get(), OrderedSignalValues(card.get(), EligibleSignalMap()));
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);

  EXPECT_FALSE(GeminiEphemeralModule::IsEnabled(&pref_service_));
  EXPECT_EQ(EphemeralHomeModuleRank::kNotShown,
            card->ComputeCardResult(selection_signals).position);

  GeminiEphemeralModule::ClearProfilePrefs(&pref_service_);

  EXPECT_TRUE(GeminiEphemeralModule::IsEnabled(&pref_service_));
  CardSelectionInfo::ShowResult result =
      card->ComputeCardResult(selection_signals);
  EXPECT_EQ(EphemeralHomeModuleRank::kTop, result.position);
  EXPECT_EQ(kGeminiEphemeralModule, result.result_label);
}

// Tests that `kEphemeralCardRankerForceShowCardParam` overrides a disabled
// feature flag, the impression cap, interaction state, and missing signals.
TEST_F(GeminiEphemeralModuleTest,
       ForceShowOverridesFeatureFlagCapAndMissingSignals) {
  auto card = std::make_unique<GeminiEphemeralModule>(&pref_service_);
  for (int i = 0; i < kTipsEphemeralCardModuleMaxImpressionCount; ++i) {
    card->OnShow(&pref_service_, nullptr);
  }
  card->OnInteract(&pref_service_, nullptr);

  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{features::kSegmentationPlatformEphemeralCardRanker,
        {{features::kEphemeralCardRankerForceShowCardParam,
          kGeminiEphemeralModule}}}},
      {features::kMagicStackGeminiTipIos});

  EXPECT_TRUE(GeminiEphemeralModule::IsEnabled(&pref_service_));

  AllCardSignals empty_signals =
      CreateAllCardSignals(card.get(), OrderedSignalValues(card.get(), {}));
  empty_signals.signal_map_[kGeminiEphemeralModule].clear();
  CardSelectionSignals selection_signals(&empty_signals,
                                         kGeminiEphemeralModule);
  CardSelectionInfo::ShowResult result =
      card->ComputeCardResult(selection_signals);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(EphemeralHomeModuleRank::kLast, result.position);
#else
  EXPECT_EQ(EphemeralHomeModuleRank::kTop, result.position);
#endif
  EXPECT_EQ(kGeminiEphemeralModule, result.result_label);
}

}  // namespace segmentation_platform::home_modules
