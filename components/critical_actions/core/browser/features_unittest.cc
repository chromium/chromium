// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/features.h"

#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace critical_actions::features {
namespace {

TEST(CriticalActionsFeaturesTest, FeatureDisabledDisablesAllChatLinkouts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kCriticalActionHistory);

  EXPECT_FALSE(IsChatLinkoutsEnabled());
  EXPECT_FALSE(IsTurnIdBasedChatLinkoutsEnabled());
}

TEST(CriticalActionsFeaturesTest, DefaultParamsWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kCriticalActionHistory);

  EXPECT_TRUE(kEnableChatLinkouts.Get());
  EXPECT_FALSE(kEnableTurnIdBasedChatLinkouts.Get());
  EXPECT_TRUE(IsChatLinkoutsEnabled());
  EXPECT_FALSE(IsTurnIdBasedChatLinkoutsEnabled());
  EXPECT_EQ(kMaxTaskToAnchorCacheCapacity.Get(), 200u);
  EXPECT_EQ(kMaxPendingDeletions.Get(), 100);
  EXPECT_EQ(kMaxPendingVisitIds.Get(), 100'000);
}

TEST(CriticalActionsFeaturesTest,
     TurnIdBasedChatLinkoutsEnabledWhenBothParamsTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kCriticalActionHistory, {{"enable_chat_linkouts", "true"},
                               {"enable_turn_id_based_chat_linkouts", "true"}});

  EXPECT_TRUE(IsChatLinkoutsEnabled());
  EXPECT_TRUE(IsTurnIdBasedChatLinkoutsEnabled());
}

TEST(CriticalActionsFeaturesTest,
     TurnIdBasedChatLinkoutsIneffectiveWhenChatLinkoutsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kCriticalActionHistory, {{"enable_chat_linkouts", "false"},
                               {"enable_turn_id_based_chat_linkouts", "true"}});

  EXPECT_FALSE(IsChatLinkoutsEnabled());
  EXPECT_FALSE(IsTurnIdBasedChatLinkoutsEnabled());
}

TEST(CriticalActionsFeaturesTest, MaxTaskToAnchorCacheCapacityOverride) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kCriticalActionHistory, {{"max_task_to_anchor_cache_capacity", "500"}});

  EXPECT_EQ(kMaxTaskToAnchorCacheCapacity.Get(), 500u);
}

TEST(CriticalActionsFeaturesTest, NegativeCacheCapacitiesFallBackToDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kCriticalActionHistory,
      {{"max_navigation_cache_capacity", "-1"},
       {"max_visit_to_actions_cache_capacity", "-1"},
       {"max_task_to_conversation_cache_capacity", "-1"},
       {"max_task_to_critical_action_ids_cache_capacity", "-1"},
       {"max_task_to_anchor_cache_capacity", "-1"}});

  EXPECT_EQ(kMaxNavigationCacheCapacity.Get(),
            kMaxNavigationCacheCapacity.default_value);
  EXPECT_EQ(kMaxVisitToActionsCacheCapacity.Get(),
            kMaxVisitToActionsCacheCapacity.default_value);
  EXPECT_EQ(kMaxTaskToConversationCacheCapacity.Get(),
            kMaxTaskToConversationCacheCapacity.default_value);
  EXPECT_EQ(kMaxTaskToCriticalActionIdsCacheCapacity.Get(),
            kMaxTaskToCriticalActionIdsCacheCapacity.default_value);
  EXPECT_EQ(kMaxTaskToAnchorCacheCapacity.Get(),
            kMaxTaskToAnchorCacheCapacity.default_value);
}

TEST(CriticalActionsFeaturesTest, MaxPendingDeletionsOverride) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kCriticalActionHistory,
      {{"max_pending_deletions", "7"}, {"max_pending_visit_ids", "42"}});

  EXPECT_EQ(kMaxPendingDeletions.Get(), 7);
  EXPECT_EQ(kMaxPendingVisitIds.Get(), 42);
}

}  // namespace
}  // namespace critical_actions::features
