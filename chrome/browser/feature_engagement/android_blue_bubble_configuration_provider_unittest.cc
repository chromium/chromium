// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feature_engagement/android_blue_bubble_configuration_provider.h"

#include <utility>

#include "base/feature_list.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "components/feature_engagement/public/configuration.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace feature_engagement {

namespace {

using ::testing::Contains;
using ::testing::Not;
using ::testing::UnorderedElementsAre;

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

// Starting config: LESS_THAN 5 in the last 360 days (config.valid = false).
// Expected config: Unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest, InvalidConfig_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  config.valid = false;
  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.trigger.comparator, Comparator(LESS_THAN, 5));
  EXPECT_TRUE(config.event_configs.empty());
}

// Starting config: LESS_THAN 5 in the last 360 days (empty trigger name).
// Expected config: Unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest, EmptyTriggerName_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "", Comparator(LESS_THAN, 5), /*window=*/360, /*storage=*/360));
  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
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

// Starting config: LESS_THAN_OR_EQUAL 2 in the last 360 days AND
//                  LESS_THAN_OR_EQUAL 0 in the last 7 days.
// Expected config: Unchanged (<= 2 allows at most 3 triggers; <= 0 allows 1).
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_PreservesCooldown_LessThanOrEqual_NoOp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(
      EventConfig("test_trigger", Comparator(LESS_THAN_OR_EQUAL, 0),
                  /*window=*/7, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger",
                                          Comparator(LESS_THAN_OR_EQUAL, 2),
                                          /*window=*/360, /*storage=*/360));

  EXPECT_FALSE(provider_.MaybeProvideFeatureConfiguration(
      kTestBlueBubbleFeature, config, {}, {}));
  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN_OR_EQUAL, 0),
                        /*window=*/7, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(
                  EventConfig("test_trigger", Comparator(LESS_THAN_OR_EQUAL, 2),
                              /*window=*/360, /*storage=*/360)));
}

// Starting config: LESS_THAN 2 in the last 30 days.
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days AND LESS_THAN 2 in the last 30 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       AddsLifetime_AddsCooldown_PreservesMidWindow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 2),
                                   /*window=*/30, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 2),
                        /*window=*/30, /*storage=*/360));
  EXPECT_THAT(
      config.event_configs,
      UnorderedElementsAre(EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                                       /*window=*/360, /*storage=*/360),
                           EventConfig("test_trigger", Comparator(EQUAL, 0),
                                       /*window=*/7, /*storage=*/360)));
}

// Starting config: LESS_THAN_OR_EQUAL 1 in the last 7 days (allows 2 triggers,
//                  so neither lifetime nor 1-trigger cooldown is satisfied).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days AND LESS_THAN_OR_EQUAL 1 in the last 7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       AddsLifetime_AddsCooldown_LessThanOrEqual) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(
      EventConfig("test_trigger", Comparator(LESS_THAN_OR_EQUAL, 1),
                  /*window=*/7, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN_OR_EQUAL, 1),
                        /*window=*/7, /*storage=*/360));
  EXPECT_THAT(
      config.event_configs,
      UnorderedElementsAre(EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                                       /*window=*/360, /*storage=*/360),
                           EventConfig("test_trigger", Comparator(EQUAL, 0),
                                       /*window=*/7, /*storage=*/360)));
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

// Starting config: EQUAL 0 in the last 90 days (90-day storage).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  90 days (storage expanded to 360 days).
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

// Starting config: LESS_THAN_OR_EQUAL 3 in the last 360 days (allows 4
//                  triggers, looser than the 3-trigger lifetime cap).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_AddsCooldown_LessThanOrEqual) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(
      EventConfig("test_trigger", Comparator(LESS_THAN_OR_EQUAL, 3),
                  /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(EQUAL, 0), /*window=*/7,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 5 in the last 360 days AND LESS_THAN 1 in the
//                  last 1 day (lifetime in trigger, cooldown in
//                  event_configs).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_TightensCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  config.event_configs.insert(EventConfig(
      "test_trigger", Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(EQUAL, 0), /*window=*/7,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 5 in the last 360 days AND LESS_THAN 1 in the
//                  last 1 day (cooldown in trigger, lifetime in
//                  event_configs).
// Expected config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_TightensCooldown_CooldownInTrigger) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger",
                                          Comparator(LESS_THAN, 5),
                                          /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 1), /*window=*/7,
                        /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(LESS_THAN, 3), /*window=*/360,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 5 in the last 360 days AND EQUAL 0 in the last
//                  7 days (cooldown in trigger, lifetime in event_configs).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_PreservesCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger",
                                          Comparator(LESS_THAN, 5),
                                          /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger, EventConfig("test_trigger", Comparator(EQUAL, 0),
                                        /*window=*/7, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(LESS_THAN, 3), /*window=*/360,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 5 in the last 360 days AND EQUAL 0 in the last
//                  7 days (lifetime in trigger, cooldown in event_configs).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_PreservesCooldown_LifetimeInTrigger) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger", Comparator(EQUAL, 0),
                                          /*window=*/7, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(EQUAL, 0), /*window=*/7,
                  /*storage=*/360)));
}

// Starting config: ANY 0 in the last 360 days AND EQUAL 1 in the last 360 days
//                  AND EQUAL 0 in the last 7 days (non-capping lifetime rules
//                  in event_configs).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days (both non-capping lifetime rules removed).
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_PreservesCooldown_RemovesUnboundedComparators) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger", Comparator(ANY, 0),
                                          /*window=*/360, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger", Comparator(EQUAL, 1),
                                          /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger, EventConfig("test_trigger", Comparator(EQUAL, 0),
                                        /*window=*/7, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(LESS_THAN, 3), /*window=*/360,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 3 in the last 3650 days.
// Expected config: LESS_THAN 3 in the last 3650 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_AddsCooldown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                                   /*window=*/3650, /*storage=*/3650));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/3650, /*storage=*/3650));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(EQUAL, 0), /*window=*/7,
                  /*storage=*/3650)));
}

// Starting config: LESS_THAN 2 in the last 360 days.
// Expected config: LESS_THAN 2 in the last 360 days AND EQUAL 0 in the last
//                  7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_AddsCooldown_StricterCap) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 2),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 2),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(EQUAL, 0), /*window=*/7,
                  /*storage=*/360)));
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

// Starting config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 1 day (cooldown in trigger, lifetime in
//                  event_configs).
// Expected config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 7 days.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_TightensCooldown_CooldownInTrigger) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360));
  config.event_configs.insert(EventConfig("test_trigger",
                                          Comparator(LESS_THAN, 3),
                                          /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 1), /*window=*/7,
                        /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(LESS_THAN, 3), /*window=*/360,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 5 in the last 360 days AND unrelated precondition
//                  events (compliant, loose-lifetime-shaped, and
//                  short-cooldown-shaped).
// Expected config: LESS_THAN 3 in the last 360 days AND EQUAL 0 in the last
//                  7 days AND all unrelated precondition events untouched.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       TightensLifetime_AddsCooldown_PreservesUnrelatedEvents) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  const EventConfig unrelated_compliant("other_event_compliant",
                                        Comparator(EQUAL, 0), /*window=*/360,
                                        /*storage=*/360);
  const EventConfig unrelated_loose_lifetime(
      "other_event_loose_lifetime", Comparator(LESS_THAN, 5), /*window=*/360,
      /*storage=*/360);
  const EventConfig unrelated_short_cooldown(
      "other_event_short_cooldown", Comparator(LESS_THAN, 1), /*window=*/1,
      /*storage=*/360);
  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  config.event_configs.insert(unrelated_compliant);
  config.event_configs.insert(unrelated_loose_lifetime);
  config.event_configs.insert(unrelated_short_cooldown);
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(
      config.event_configs,
      UnorderedElementsAre(unrelated_compliant, unrelated_loose_lifetime,
                           unrelated_short_cooldown,
                           EventConfig("test_trigger", Comparator(EQUAL, 0),
                                       /*window=*/7, /*storage=*/360)));
}

// Starting config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 1 day (30-day storage on trigger; exercises short
//                  storage expansion on the cooldown-only path).
// Expected config: LESS_THAN 3 in the last 360 days AND LESS_THAN 1 in the
//                  last 7 days (trigger storage expanded to 360 days).
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       PreservesLifetime_TightensCooldown_ExpandsShortStorage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  FeatureConfig config = CreateBaseConfig(EventConfig(
      "test_trigger", Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/30));
  config.event_configs.insert(EventConfig("test_trigger",
                                          Comparator(LESS_THAN, 3),
                                          /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(provider_.MaybeProvideFeatureConfiguration(kTestBlueBubbleFeature,
                                                         config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 1), /*window=*/7,
                        /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(LESS_THAN, 3), /*window=*/360,
                  /*storage=*/360)));
}

// Starting config: LESS_THAN 5 in the last 360 days (production allowlist with
//                  a real blue-bubble feature and a non-allowlisted feature).
// Expected config: Real blue-bubble feature is tightened to LESS_THAN 3 in the
//                  last 360 days AND EQUAL 0 in the last 7 days;
//                  non-allowlisted feature is unchanged.
TEST_F(AndroidBlueBubbleConfigurationProviderTest,
       ProductionAllowlist_AppliesToRealBlueBubbleFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome::android::kUserEducationFramework,
       chrome::android::kUserEducationBlueBubbleCooldownGroup},
      {});

  AndroidBlueBubbleConfigurationProvider production_provider;
  FeatureConfig config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(production_provider.MaybeProvideFeatureConfiguration(
      kIPHTabSwitcherButtonFeature, config, {}, {}));

  EXPECT_EQ(config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 3),
                        /*window=*/360, /*storage=*/360));
  EXPECT_THAT(config.event_configs,
              UnorderedElementsAre(EventConfig(
                  "test_trigger", Comparator(EQUAL, 0), /*window=*/7,
                  /*storage=*/360)));

  FeatureConfig non_blue_bubble_config =
      CreateBaseConfig(EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                                   /*window=*/360, /*storage=*/360));
  EXPECT_FALSE(production_provider.MaybeProvideFeatureConfiguration(
      kTestNonBlueBubbleFeature, non_blue_bubble_config, {}, {}));
  EXPECT_EQ(non_blue_bubble_config.trigger,
            EventConfig("test_trigger", Comparator(LESS_THAN, 5),
                        /*window=*/360, /*storage=*/360));
  EXPECT_TRUE(non_blue_bubble_config.event_configs.empty());
}

}  // namespace feature_engagement
