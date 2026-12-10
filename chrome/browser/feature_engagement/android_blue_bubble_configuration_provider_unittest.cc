// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feature_engagement/android_blue_bubble_configuration_provider.h"

#include <utility>

#include "base/feature_list.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "components/feature_engagement/public/configuration.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace feature_engagement {

namespace {

using ::testing::Contains;
using ::testing::Not;

BASE_FEATURE(kTestBlueBubbleFeature, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTestNonBlueBubbleFeature, base::FEATURE_ENABLED_BY_DEFAULT);

FeatureConfig CreateBaseConfig(EventConfig trigger) {
  FeatureConfig config;
  config.valid = true;
  config.trigger = std::move(trigger);
  config.used = EventConfig("test_used", Comparator(EQUAL, 0), /*window=*/360,
                            /*storage=*/360);
  return config;
}

}  // namespace

class AndroidBlueBubbleConfigurationProviderTest : public testing::Test {
 protected:
  AndroidBlueBubbleConfigurationProvider provider_ =
      AndroidBlueBubbleConfigurationProvider::CreateForTesting(
          {&kTestBlueBubbleFeature});
};

// Starting config: LESS_THAN 5 in the last 360 days (cooldown group flag OFF).
// Expected config: Unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       FlagDisabled_CooldownGroup_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework},
      {chrome::android::kUserEducationBlueBubbleCooldownGroup});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.trigger.comparator, Comparator(LESS_THAN, 5));
  EXPECT_TRUE(config.event_configs.empty());
}

// Starting config: LESS_THAN 5 in the last 360 days (framework flag OFF).
// Expected config: Unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       FlagDisabled_Framework_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {chrome::android::kUserEducationFramework});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.trigger.comparator, Comparator(LESS_THAN, 5));
  EXPECT_TRUE(config.event_configs.empty());
}

// Starting config: LESS_THAN 5 in the last 360 days (feature not in allowlist).
// Expected config: Unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest, NonBlueBubbleFeature_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestNonBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.trigger.comparator, Comparator(LESS_THAN, 5));
  EXPECT_TRUE(config.event_configs.empty());
}

// Starting config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
// Expected config: Unchanged (already meets both lifetime and cooldown limits).
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_PreservesCooldown_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger",
                                          Comparator(LESS_THAN, 3),
                                          /*window=*/360, /*storage=*/360));

  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.event_configs.size(), 1u);
}

// Starting config: EQUAL 0 in the last 360 days (satisfies both limits).
// Expected config: Unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_PreservesCooldown_OnePerLifetime_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360));
  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.trigger, EventConfig("test_trigger", Comparator(EQUAL, 0),
                                        /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(config.event_configs.empty());
}

// Starting config: LESS_THAN 1 in the last 1 day.
// Expected config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       AddsLifetime_TightensCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/90));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 1), /*window=*/7,
                        /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              Contains(EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                                   /*window=*/360, /*storage=*/360)));
}

// Starting config: EQUAL 0 in the last 90 days.
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  90 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       AddsLifetime_PreservesCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(EQUAL, 0), /*window=*/90, /*storage=*/90));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger, EventConfig("test_trigger", Comparator(EQUAL, 0),
                                        /*window=*/90, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              Contains(EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                                   /*window=*/360, /*storage=*/360)));
  EXPECT_EQ(config.event_configs.size(), 1u);
}

// Starting config: LESS_THAN 5 in the last 360 days.
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_AddsCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              Contains(EventConfig("test_trigger", Comparator(EQUAL, 0),
                                   /*window=*/7, /*storage=*/360)));
}

// Starting config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 1 day.
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_TightensCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                                   /*window=*/360, /*storage=*/360));
  config.event_configs.insert(EventConfig(
      "test_trigger", Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360));

  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_THAT(config.event_configs,
              Not(Contains(EventConfig("test_trigger", Comparator(LESS_THAN, 1),
                                       /*window=*/1, /*storage=*/360))));
  EXPECT_THAT(config.event_configs,
              Contains(EventConfig("test_trigger", Comparator(EQUAL, 0),
                                   /*window=*/7, /*storage=*/360)));
}

}  // namespace feature_engagement
