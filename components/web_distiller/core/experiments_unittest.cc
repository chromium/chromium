// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/experiments.h"

#include <optional>
#include <string_view>

#include "base/command_line.h"
#include "base/metrics/field_trial.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "components/web_distiller/core/web_distiller_switches.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace web_distiller {
namespace {

DistillerHeuristicsType GetTypeWithState(
    std::optional<std::string_view> switch_value,
    std::optional<std::string_view> trial_group) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kDistillerHeuristics);
  if (switch_value.has_value()) {
    command_line.GetProcessCommandLine()->AppendSwitchASCII(
        switches::kDistillerHeuristics, *switch_value);
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithEmptyFeatureAndFieldTrialLists();
  if (trial_group.has_value()) {
    EXPECT_NE(nullptr, base::FieldTrialList::CreateFieldTrial("ReaderModeUI",
                                                              *trial_group));
  }

  return GetDistillerHeuristicsType();
}

TEST(ExperimentsTest, SwitchValuesMapToExpectedTypes) {
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(switches::distiller_heuristics::kAdaBoost,
                             std::nullopt));
  EXPECT_EQ(DistillerHeuristicsType::ALL_ARTICLES,
            GetTypeWithState(switches::distiller_heuristics::kAllArticles,
                             std::nullopt));
  EXPECT_EQ(DistillerHeuristicsType::OG_ARTICLE,
            GetTypeWithState(switches::distiller_heuristics::kOGArticle,
                             std::nullopt));
  EXPECT_EQ(DistillerHeuristicsType::ALWAYS_TRUE,
            GetTypeWithState(switches::distiller_heuristics::kAlwaysTrue,
                             std::nullopt));
  EXPECT_EQ(
      DistillerHeuristicsType::NONE,
      GetTypeWithState(switches::distiller_heuristics::kNone, std::nullopt));
}

TEST(ExperimentsTest, SwitchOverridesConflictingFieldTrial) {
  EXPECT_EQ(DistillerHeuristicsType::NONE,
            GetTypeWithState(switches::distiller_heuristics::kNone,
                             "AdaBoost_Control"));
  EXPECT_EQ(DistillerHeuristicsType::ALWAYS_TRUE,
            GetTypeWithState(switches::distiller_heuristics::kAlwaysTrue,
                             "Disabled"));
  EXPECT_EQ(DistillerHeuristicsType::OG_ARTICLE,
            GetTypeWithState(switches::distiller_heuristics::kOGArticle,
                             "AllArticles_Enabled"));
}

TEST(ExperimentsTest, SwitchStillActivatesFieldTrial) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kDistillerHeuristics);
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDistillerHeuristics, switches::distiller_heuristics::kNone);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_NE(nullptr, base::FieldTrialList::CreateFieldTrial(
                         "ReaderModeUI", "AdaBoost_Control"));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive("ReaderModeUI"));

  EXPECT_EQ(DistillerHeuristicsType::NONE, GetDistillerHeuristicsType());
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("ReaderModeUI"));
}

TEST(ExperimentsTest, FieldTrialGroupPrefixCaseInsensitive) {
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, "AdaBoost_Control"));
  EXPECT_EQ(DistillerHeuristicsType::ALL_ARTICLES,
            GetTypeWithState(std::nullopt, "ALLARTICLES_x"));
  EXPECT_EQ(DistillerHeuristicsType::OG_ARTICLE,
            GetTypeWithState(std::nullopt, "OGArticleFoo"));
  EXPECT_EQ(DistillerHeuristicsType::OG_ARTICLE,
            GetTypeWithState(std::nullopt, "ogarticle"));
  EXPECT_EQ(DistillerHeuristicsType::NONE,
            GetTypeWithState(std::nullopt, "Disabled"));
  EXPECT_EQ(DistillerHeuristicsType::NONE,
            GetTypeWithState(std::nullopt, "disabled_2"));
}

TEST(ExperimentsTest, FieldTrialMatchesPrefixOnly) {
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, "Control_Disabled"));
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, "xDisabled"));
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, "Control_AllArticles"));
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, "Control_OGArticle"));
}

TEST(ExperimentsTest, DefaultsToAdaBoostWhenUnsetOrUnknown) {
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, std::nullopt));
  EXPECT_EQ(DistillerHeuristicsType::ADABOOST_MODEL,
            GetTypeWithState(std::nullopt, "UnknownGroup"));
}

TEST(ExperimentsTest, EmptySwitchFallsThroughToFieldTrial) {
  EXPECT_EQ(DistillerHeuristicsType::NONE, GetTypeWithState("", "Disabled"));
  EXPECT_EQ(DistillerHeuristicsType::ALL_ARTICLES,
            GetTypeWithState("", "AllArticles_Enabled"));
}

TEST(ExperimentsTest, InvalidSwitchValueHitsNotReached) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kDistillerHeuristics);
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDistillerHeuristics, "invalid_heuristic");
  EXPECT_NOTREACHED_DEATH(GetDistillerHeuristicsType());
}

}  // namespace
}  // namespace web_distiller
