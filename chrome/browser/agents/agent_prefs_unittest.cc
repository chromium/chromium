// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_prefs.h"

#include "base/i18n/rtl.h"
#include "base/time/time.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents::prefs {
namespace {

class AgentPrefsTest : public testing::Test {
 protected:
  AgentPrefsTest() { RegisterProfilePrefs(prefs_.registry()); }

  sync_preferences::TestingPrefServiceSyncable prefs_;
};

TEST_F(AgentPrefsTest, RegistersExpectedDefaults) {
  EXPECT_FALSE(prefs_.GetBoolean(kAgentsAutoApprovePermissions));
  EXPECT_EQ(kDefaultEntryPointPosition, GetEntryPointPosition(&prefs_));
  EXPECT_EQ(kDefaultLeftClickAction, GetLeftClickAction(&prefs_));
  EXPECT_EQ(kDefaultHoverBehavior, GetHoverBehavior(&prefs_));
  EXPECT_EQ(base::Milliseconds(kDefaultHoverDelayMs), GetHoverDelay(&prefs_));
  EXPECT_EQ(kDefaultFlyoutContent, GetFlyoutContent(&prefs_));
  EXPECT_EQ(GetDefaultSidePanelRightAligned(),
            IsSidePanelRightAligned(&prefs_));
  EXPECT_EQ(kDefaultTabIndicatorStyle, GetTabIndicatorStyle(&prefs_));
}

TEST_F(AgentPrefsTest, NullPrefsReturnsDefaults) {
  EXPECT_EQ(kDefaultEntryPointPosition, GetEntryPointPosition(nullptr));
  EXPECT_EQ(kDefaultLeftClickAction, GetLeftClickAction(nullptr));
  EXPECT_EQ(kDefaultHoverBehavior, GetHoverBehavior(nullptr));
  EXPECT_EQ(base::Milliseconds(kDefaultHoverDelayMs), GetHoverDelay(nullptr));
  EXPECT_EQ(kDefaultFlyoutContent, GetFlyoutContent(nullptr));
  EXPECT_EQ(GetDefaultSidePanelRightAligned(),
            IsSidePanelRightAligned(nullptr));
  EXPECT_EQ(kDefaultTabIndicatorStyle, GetTabIndicatorStyle(nullptr));
}

TEST_F(AgentPrefsTest, EnumGettersValidateRangeAndFallbackToDefaults) {
  prefs_.SetInteger(kAgentsEntryPointPosition,
                    static_cast<int>(EntryPointPosition::kLeftOfOmnibox));
  EXPECT_EQ(EntryPointPosition::kLeftOfOmnibox, GetEntryPointPosition(&prefs_));
  prefs_.SetInteger(kAgentsEntryPointPosition, -1);
  EXPECT_EQ(kDefaultEntryPointPosition, GetEntryPointPosition(&prefs_));
  prefs_.SetInteger(kAgentsEntryPointPosition,
                    static_cast<int>(EntryPointPosition::kMaxValue) + 1);
  EXPECT_EQ(kDefaultEntryPointPosition, GetEntryPointPosition(&prefs_));

  prefs_.SetInteger(kAgentsLeftClickAction,
                    static_cast<int>(LeftClickAction::kChatAboutCurrentTab));
  EXPECT_EQ(LeftClickAction::kChatAboutCurrentTab, GetLeftClickAction(&prefs_));
  prefs_.SetInteger(kAgentsLeftClickAction, -5);
  EXPECT_EQ(kDefaultLeftClickAction, GetLeftClickAction(&prefs_));
  prefs_.SetInteger(kAgentsLeftClickAction,
                    static_cast<int>(LeftClickAction::kMaxValue) + 1);
  EXPECT_EQ(kDefaultLeftClickAction, GetLeftClickAction(&prefs_));

  prefs_.SetInteger(kAgentsHoverBehavior,
                    static_cast<int>(HoverBehavior::kOpenFlyoutPermanent));
  EXPECT_EQ(HoverBehavior::kOpenFlyoutPermanent, GetHoverBehavior(&prefs_));
  prefs_.SetInteger(kAgentsHoverBehavior, -1);
  EXPECT_EQ(kDefaultHoverBehavior, GetHoverBehavior(&prefs_));
  prefs_.SetInteger(kAgentsHoverBehavior,
                    static_cast<int>(HoverBehavior::kMaxValue) + 1);
  EXPECT_EQ(kDefaultHoverBehavior, GetHoverBehavior(&prefs_));

  prefs_.SetInteger(kAgentsTabIndicatorStyle,
                    static_cast<int>(TabIndicatorStyle::kLeftOfFavicon));
  EXPECT_EQ(TabIndicatorStyle::kLeftOfFavicon, GetTabIndicatorStyle(&prefs_));
  prefs_.SetInteger(kAgentsTabIndicatorStyle,
                    static_cast<int>(TabIndicatorStyle::kAroundFavicon));
  EXPECT_EQ(TabIndicatorStyle::kAroundFavicon, GetTabIndicatorStyle(&prefs_));
  prefs_.SetInteger(kAgentsTabIndicatorStyle,
                    static_cast<int>(TabIndicatorStyle::kAroundTab));
  EXPECT_EQ(TabIndicatorStyle::kAroundTab, GetTabIndicatorStyle(&prefs_));
  prefs_.SetInteger(kAgentsTabIndicatorStyle, -1);
  EXPECT_EQ(kDefaultTabIndicatorStyle, GetTabIndicatorStyle(&prefs_));
  prefs_.SetInteger(kAgentsTabIndicatorStyle,
                    static_cast<int>(TabIndicatorStyle::kMaxValue) + 1);
  EXPECT_EQ(kDefaultTabIndicatorStyle, GetTabIndicatorStyle(&prefs_));
}

TEST_F(AgentPrefsTest, FlyoutContentHonorsPref) {
  prefs_.SetInteger(kAgentsFlyoutContent,
                    static_cast<int>(FlyoutContent::kAgent));
  EXPECT_EQ(FlyoutContent::kAgent, GetFlyoutContent(&prefs_));
}

TEST_F(AgentPrefsTest, FlyoutContentFallsBackToDefaultWhenNegative) {
  prefs_.SetInteger(kAgentsFlyoutContent, -1);
  EXPECT_EQ(kDefaultFlyoutContent, GetFlyoutContent(&prefs_));
}

TEST_F(AgentPrefsTest, FlyoutContentFallsBackToDefaultWhenAboveMax) {
  prefs_.SetInteger(kAgentsFlyoutContent,
                    static_cast<int>(FlyoutContent::kMaxValue) + 1);
  EXPECT_EQ(kDefaultFlyoutContent, GetFlyoutContent(&prefs_));
}

TEST_F(AgentPrefsTest, HoverDelayClampsToValidRange) {
  prefs_.SetInteger(kAgentsHoverDelayMs, -100);
  EXPECT_EQ(base::Milliseconds(0), GetHoverDelay(&prefs_));

  prefs_.SetInteger(kAgentsHoverDelayMs, 0);
  EXPECT_EQ(base::Milliseconds(0), GetHoverDelay(&prefs_));

  prefs_.SetInteger(kAgentsHoverDelayMs, 450);
  EXPECT_EQ(base::Milliseconds(450), GetHoverDelay(&prefs_));

  prefs_.SetInteger(kAgentsHoverDelayMs, kMaxHoverDelayMs);
  EXPECT_EQ(base::Milliseconds(kMaxHoverDelayMs), GetHoverDelay(&prefs_));

  prefs_.SetInteger(kAgentsHoverDelayMs, kMaxHoverDelayMs + 500);
  EXPECT_EQ(base::Milliseconds(kMaxHoverDelayMs), GetHoverDelay(&prefs_));
}

TEST_F(AgentPrefsTest, SidePanelRightAlignedHonorsPrefAndClear) {
  EXPECT_EQ(base::i18n::IsRTL(), IsSidePanelRightAligned(&prefs_));
  prefs_.SetBoolean(kAgentsSidePanelRightAligned, true);
  EXPECT_TRUE(IsSidePanelRightAligned(&prefs_));
  prefs_.SetBoolean(kAgentsSidePanelRightAligned, false);
  EXPECT_FALSE(IsSidePanelRightAligned(&prefs_));
  prefs_.ClearPref(kAgentsSidePanelRightAligned);
  EXPECT_EQ(base::i18n::IsRTL(), IsSidePanelRightAligned(&prefs_));
}

}  // namespace
}  // namespace agents::prefs
