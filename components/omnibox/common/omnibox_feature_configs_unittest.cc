// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/common/omnibox_feature_configs.h"

#include "base/test/scoped_feature_list.h"
#include "components/omnibox/common/omnibox_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace omnibox_feature_configs {

TEST(MobileContextualSuggestionsConfigTest, DisabledByDefault) {
  ScopedConfigForTesting<MobileContextualSuggestions> scoped_config;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kMobileContextualSuggestions);
  scoped_config.Reset();

  const auto& config = MobileContextualSuggestions::Get();
  EXPECT_FALSE(config.enabled);
  EXPECT_FALSE(config.ShowSectionTitle());
  EXPECT_FALSE(config.AskShortcutFirst());
  EXPECT_EQ(config.EffectiveContextualSuggestionsLimit(), 0u);
  EXPECT_EQ(config.AskShortcutLimit(), 0u);
}

TEST(MobileContextualSuggestionsConfigTest, DefaultArmIsTitleAskBottom) {
  ScopedConfigForTesting<MobileContextualSuggestions> scoped_config;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kMobileContextualSuggestions);
  scoped_config.Reset();

  const auto& config = MobileContextualSuggestions::Get();
  EXPECT_TRUE(config.enabled);
  EXPECT_EQ(config.arm, MobileContextualSuggestions::Arm::kTitleAskBottom);
  EXPECT_TRUE(config.ShowSectionTitle());
  EXPECT_FALSE(config.AskShortcutFirst());
  EXPECT_EQ(config.EffectiveContextualSuggestionsLimit(), 2u);
  EXPECT_EQ(config.AskShortcutLimit(), 1u);
}

TEST(MobileContextualSuggestionsConfigTest, MvtAblationArm) {
  ScopedConfigForTesting<MobileContextualSuggestions> scoped_config;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kMobileContextualSuggestions,
      {{"arm", "mvt_ablation"}, {"contextual_suggestions_limit", "3"}});
  scoped_config.Reset();

  const auto& config = MobileContextualSuggestions::Get();
  EXPECT_TRUE(config.enabled);
  EXPECT_EQ(config.arm, MobileContextualSuggestions::Arm::kMvtAblation);
  EXPECT_FALSE(config.ShowSectionTitle());
  EXPECT_FALSE(config.AskShortcutFirst());
  EXPECT_EQ(config.EffectiveContextualSuggestionsLimit(), 0u);
  EXPECT_EQ(config.AskShortcutLimit(), 0u);
}

TEST(MobileContextualSuggestionsConfigTest, TitleAskTopAndCustomLimit) {
  ScopedConfigForTesting<MobileContextualSuggestions> scoped_config;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kMobileContextualSuggestions,
      {{"arm", "title_ask_top"}, {"contextual_suggestions_limit", "3"}});
  scoped_config.Reset();

  const auto& config = MobileContextualSuggestions::Get();
  EXPECT_TRUE(config.enabled);
  EXPECT_EQ(config.arm, MobileContextualSuggestions::Arm::kTitleAskTop);
  EXPECT_TRUE(config.ShowSectionTitle());
  EXPECT_TRUE(config.AskShortcutFirst());
  EXPECT_EQ(config.EffectiveContextualSuggestionsLimit(), 3u);
  EXPECT_EQ(config.AskShortcutLimit(), 1u);
}

TEST(MobileContextualSuggestionsConfigTest, NoTitleAskTopClampsNegativeLimit) {
  ScopedConfigForTesting<MobileContextualSuggestions> scoped_config;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kMobileContextualSuggestions,
      {{"arm", "no_title_ask_top"}, {"contextual_suggestions_limit", "-2"}});
  scoped_config.Reset();

  const auto& config = MobileContextualSuggestions::Get();
  EXPECT_TRUE(config.enabled);
  EXPECT_EQ(config.arm, MobileContextualSuggestions::Arm::kNoTitleAskTop);
  EXPECT_FALSE(config.ShowSectionTitle());
  EXPECT_TRUE(config.AskShortcutFirst());
  EXPECT_EQ(config.EffectiveContextualSuggestionsLimit(), 0u);
  EXPECT_EQ(config.AskShortcutLimit(), 1u);
}

}  // namespace omnibox_feature_configs
