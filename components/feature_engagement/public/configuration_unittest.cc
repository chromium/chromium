// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/public/configuration.h"

#include <optional>
#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "components/feature_engagement/public/feature_configurations.h"
#include "components/feature_engagement/public/feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace feature_engagement {

TEST(ComparatorTest, Any) {
  EXPECT_TRUE(Comparator(ANY, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(ANY, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(ANY, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(ANY, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(ANY, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, AnyRelaxed) {
  EXPECT_TRUE(Comparator(ANY_RELAXED, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, LessThan) {
  EXPECT_FALSE(Comparator(LESS_THAN, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(LESS_THAN, 1).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(LESS_THAN, 1).MeetsCriteria(1));
  EXPECT_FALSE(Comparator(LESS_THAN, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(LESS_THAN, 10).MeetsCriteria(9));
  EXPECT_FALSE(Comparator(LESS_THAN, 10).MeetsCriteria(10));
  EXPECT_FALSE(Comparator(LESS_THAN, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, GreaterThan) {
  EXPECT_FALSE(Comparator(GREATER_THAN, 0).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(GREATER_THAN, 1).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(GREATER_THAN, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(GREATER_THAN, 1).MeetsCriteria(2));
  EXPECT_FALSE(Comparator(GREATER_THAN, 10).MeetsCriteria(9));
  EXPECT_FALSE(Comparator(GREATER_THAN, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(GREATER_THAN, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, LessThanOrEqual) {
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 1).MeetsCriteria(1));
  EXPECT_FALSE(Comparator(LESS_THAN_OR_EQUAL, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 10).MeetsCriteria(10));
  EXPECT_FALSE(Comparator(LESS_THAN_OR_EQUAL, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, GreaterThanOrEqual) {
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 0).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(GREATER_THAN_OR_EQUAL, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 1).MeetsCriteria(2));
  EXPECT_FALSE(Comparator(GREATER_THAN_OR_EQUAL, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, Equal) {
  EXPECT_TRUE(Comparator(EQUAL, 0).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(EQUAL, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(EQUAL, 1).MeetsCriteria(1));
  EXPECT_FALSE(Comparator(EQUAL, 1).MeetsCriteria(2));
  EXPECT_FALSE(Comparator(EQUAL, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(EQUAL, 10).MeetsCriteria(10));
  EXPECT_FALSE(Comparator(EQUAL, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, NotEqual) {
  EXPECT_FALSE(Comparator(NOT_EQUAL, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 1).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(NOT_EQUAL, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 10).MeetsCriteria(9));
  EXPECT_FALSE(Comparator(NOT_EQUAL, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 10).MeetsCriteria(11));
}

TEST(FeatureConfigurationsTest, ClientSideConfigsSetTriggerAndUsed) {
  // Pre-existing configs that landed without `config.used`. Adding new entries
  // requires `[UserEducation.MissingUsedException]=<bug or design doc>` in the
  // CL description; if a feature has no meaningful used event, configure
  // `config.used` with `kAlwaysTrue` and `window=0` instead.
  static constexpr auto kMissingUsedExceptions =
      base::MakeFixedFlatSet<std::string_view>({
          // keep-sorted start
          "IPH_AimActivationHint",
          "IPH_AppRatingPrompt",
          "IPH_AutofillDisabledVirtualCardSuggestion",
          "IPH_ContextualPageActions_ActionChip",
          "IPH_DefaultBrowserPromoMagicStack",
          "IPH_PasswordsManagementBubbleAfterSave",
          "IPH_PasswordsManagementBubbleDuringSignin",
          "IPH_PerformanceInterventionDialogFeature",
          "IPH_PriceTrackingEmailConsentFeature",
          "IPH_PriceTrackingPageActionIconLabelFeature",
          "IPH_ReaderModeDistillInApp",
          "IPH_ShoppingCollectionFeature",
          "IPH_TabGroupShareUpdate",
          "IPH_TabGroupShareVersionUpdate",
          "IPH_TabGroupsRemoteGroup",
          "IPH_iOSGeminiImageRemixFeature",
          "IPH_iOSLensOverlayEscapeHatchTip",
          "IPH_iOSPromoAllTabs",
          "IPH_iOSPromoGenericDefaultBrowser",
          "IPH_iOSPromoMadeForIOS",
          "IPH_iOSPromoStaySafe",
          "IPH_iOSSwitchAccountsWithNTPAccountParticleDiscFeature",
          // keep-sorted end
      });

  for (const base::Feature* feature : GetAllFeatures()) {
    std::optional<FeatureConfig> config = GetClientSideFeatureConfig(feature);
    if (!config.has_value()) {
      continue;
    }
    EXPECT_TRUE(config->valid) << feature->name;
    EXPECT_NE(config->trigger, EventConfig()) << feature->name;
    EXPECT_FALSE(config->trigger.name.empty()) << feature->name;

    if (kMissingUsedExceptions.contains(feature->name)) {
      EXPECT_EQ(config->used, EventConfig())
          << feature->name
          << " now configures `used`; remove it from kMissingUsedExceptions.";
    } else {
      EXPECT_NE(config->used, EventConfig())
          << feature->name
          << " must configure `config.used` (for features with no meaningful "
             "used event, set `config.used` with `kAlwaysTrue` and window 0; "
             "see components/feature_engagement/README.md#FeatureConfig).";
      EXPECT_FALSE(config->used.name.empty()) << feature->name;
    }
  }
}

}  // namespace feature_engagement
