// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_prefs.h"

#include "base/i18n/rtl.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents::prefs {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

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
  EXPECT_EQ(kDefaultShowNotificationCenterButton,
            ShouldShowNotificationCenterButton(&prefs_));
  EXPECT_EQ(kDefaultShowActuationOverlay, ShouldShowActuationOverlay(&prefs_));
  EXPECT_THAT(GetAlwaysAllowedOrigins(&prefs_), IsEmpty());
  EXPECT_THAT(GetAlwaysDisallowedOrigins(&prefs_), IsEmpty());
  EXPECT_TRUE(prefs_.GetList(kAgentsUnpinnedExtensionIds).empty());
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
  EXPECT_EQ(kDefaultShowNotificationCenterButton,
            ShouldShowNotificationCenterButton(nullptr));
  EXPECT_EQ(kDefaultShowActuationOverlay, ShouldShowActuationOverlay(nullptr));
  EXPECT_THAT(GetAlwaysAllowedOrigins(nullptr), IsEmpty());
  EXPECT_THAT(GetAlwaysDisallowedOrigins(nullptr), IsEmpty());
  const url::Origin example = url::Origin::Create(GURL("https://example.com"));
  EXPECT_FALSE(IsOriginAlwaysAllowed(nullptr, example));
  EXPECT_FALSE(IsOriginAlwaysDisallowed(nullptr, example));
  EXPECT_FALSE(AddAlwaysAllowedOrigin(nullptr, example));
  EXPECT_FALSE(AddAlwaysDisallowedOrigin(nullptr, example));
  EXPECT_TRUE(IsAgentPinned(nullptr, "agent-a"));
  SetAgentPinned(nullptr, "agent-a", false);
  ToggleAgentPinned(nullptr, "agent-a");
}

TEST_F(AgentPrefsTest, EnumGettersValidateRangeAndFallbackToDefaults) {
  prefs_.SetInteger(kAgentsEntryPointPosition,
                    static_cast<int>(EntryPointPosition::kLeftOfOmnibox));
  EXPECT_EQ(EntryPointPosition::kLeftOfOmnibox, GetEntryPointPosition(&prefs_));
  prefs_.SetInteger(kAgentsEntryPointPosition,
                    static_cast<int>(EntryPointPosition::kFollowGlic));
  EXPECT_EQ(EntryPointPosition::kFollowGlic, GetEntryPointPosition(&prefs_));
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

TEST_F(AgentPrefsTest, ShowNotificationCenterButtonDefaultsToFalse) {
  EXPECT_FALSE(ShouldShowNotificationCenterButton(&prefs_));
}

TEST_F(AgentPrefsTest, ShowNotificationCenterButtonHonorsFalse) {
  prefs_.SetBoolean(kAgentsShowNotificationCenterButton, true);
  prefs_.SetBoolean(kAgentsShowNotificationCenterButton, false);
  EXPECT_FALSE(ShouldShowNotificationCenterButton(&prefs_));
}

TEST_F(AgentPrefsTest, ShowNotificationCenterButtonHonorsTrue) {
  prefs_.SetBoolean(kAgentsShowNotificationCenterButton, false);
  prefs_.SetBoolean(kAgentsShowNotificationCenterButton, true);
  EXPECT_TRUE(ShouldShowNotificationCenterButton(&prefs_));
}

TEST_F(AgentPrefsTest, ShowActuationOverlayHonorsPref) {
  prefs_.SetBoolean(kAgentsShowActuationOverlay, false);
  EXPECT_FALSE(ShouldShowActuationOverlay(&prefs_));
  prefs_.SetBoolean(kAgentsShowActuationOverlay, true);
  EXPECT_TRUE(ShouldShowActuationOverlay(&prefs_));
}

TEST_F(AgentPrefsTest, ParseOriginSettingNormalizesAndValidates) {
  EXPECT_EQ(url::Origin::Create(GURL("https://example.com")),
            ParseOriginSetting("https://example.com"));
  EXPECT_EQ(url::Origin::Create(GURL("https://example.com")),
            ParseOriginSetting("  https://example.com:443/path?a=1#frag  "));
  EXPECT_EQ(url::Origin::Create(GURL("http://localhost:8080")),
            ParseOriginSetting("http://localhost:8080/dashboard"));
  EXPECT_EQ(url::Origin::Create(GURL("https://example.com")),
            ParseOriginSetting("example.com"));
  EXPECT_EQ(url::Origin::Create(GURL("https://localhost:8080")),
            ParseOriginSetting("localhost:8080"));
  EXPECT_EQ(url::Origin::Create(GURL("https://127.0.0.1:3000")),
            ParseOriginSetting("127.0.0.1:3000"));
  EXPECT_EQ(url::Origin::Create(GURL("https://[::1]:8080")),
            ParseOriginSetting("[::1]:8080"));

  EXPECT_EQ(std::nullopt, ParseOriginSetting(""));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("   "));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("not-a-site"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("example.com bad"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("chrome://settings"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("file:///etc/passwd"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("javascript:alert(1)"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("about:blank"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("https://user:pass@example.com"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("https://"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("example..com"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("12345"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("https://12345"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("127.1"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("0x7f000001"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("https://example.com:0"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("http://example.com:0"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("example.com:0"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("*.example.com"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("https://*.example.com"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("a.com,b.com"));
  EXPECT_EQ(std::nullopt, ParseOriginSetting("https://a.com,b.com"));
}

TEST_F(AgentPrefsTest, OriginListsEnforceMutualExclusionAndDisallowPrecedence) {
  const url::Origin alpha = url::Origin::Create(GURL("https://alpha.example"));
  const url::Origin beta = url::Origin::Create(GURL("https://beta.example"));
  const url::Origin chrome_origin =
      url::Origin::Create(GURL("chrome://settings"));
  const url::Origin port_zero_origin =
      url::Origin::Create(GURL("https://example.com:0"));

  EXPECT_FALSE(AddAlwaysAllowedOrigin(&prefs_, chrome_origin));
  EXPECT_FALSE(AddAlwaysAllowedOrigin(&prefs_, port_zero_origin));
  EXPECT_FALSE(AddAlwaysAllowedOrigin(&prefs_, url::Origin()));
  EXPECT_FALSE(AddAlwaysDisallowedOrigin(&prefs_, chrome_origin));
  EXPECT_FALSE(AddAlwaysDisallowedOrigin(&prefs_, port_zero_origin));
  EXPECT_FALSE(AddAlwaysDisallowedOrigin(&prefs_, url::Origin()));

  EXPECT_TRUE(AddAlwaysAllowedOrigin(&prefs_, alpha));
  EXPECT_TRUE(AddAlwaysAllowedOrigin(&prefs_, alpha));  // Deduplicated.
  EXPECT_TRUE(AddAlwaysAllowedOrigin(&prefs_, beta));
  EXPECT_THAT(GetAlwaysAllowedOrigins(&prefs_), ElementsAre(alpha, beta));
  EXPECT_TRUE(IsOriginAlwaysAllowed(&prefs_, alpha));
  EXPECT_FALSE(IsOriginAlwaysDisallowed(&prefs_, alpha));

  // Moving `alpha` to disallowed removes it from allowed.
  EXPECT_TRUE(AddAlwaysDisallowedOrigin(&prefs_, alpha));
  EXPECT_THAT(GetAlwaysAllowedOrigins(&prefs_), ElementsAre(beta));
  EXPECT_THAT(GetAlwaysDisallowedOrigins(&prefs_), ElementsAre(alpha));
  EXPECT_FALSE(IsOriginAlwaysAllowed(&prefs_, alpha));
  EXPECT_TRUE(IsOriginAlwaysDisallowed(&prefs_, alpha));

  // Moving `alpha` back to allowed removes it from disallowed.
  EXPECT_TRUE(AddAlwaysAllowedOrigin(&prefs_, alpha));
  EXPECT_THAT(GetAlwaysAllowedOrigins(&prefs_), ElementsAre(beta, alpha));
  EXPECT_THAT(GetAlwaysDisallowedOrigins(&prefs_), IsEmpty());

  // Removing entries updates prefs cleanly.
  RemoveAlwaysAllowedOrigin(&prefs_, alpha);
  EXPECT_THAT(GetAlwaysAllowedOrigins(&prefs_), ElementsAre(beta));
  RemoveAlwaysDisallowedOrigin(&prefs_, beta);  // No-op when absent.

  // If raw prefs ever contain the same origin in both lists, disallow wins.
  base::ListValue allowed_list;
  allowed_list.Append("https://alpha.example");
  allowed_list.Append("not-valid");
  allowed_list.Append("https://alpha.example");
  allowed_list.Append("https://beta.example");
  prefs_.SetList(kAgentsAlwaysAllowedOrigins, std::move(allowed_list));

  base::ListValue disallowed_list;
  disallowed_list.Append("https://alpha.example");
  prefs_.SetList(kAgentsAlwaysDisallowedOrigins, std::move(disallowed_list));

  EXPECT_THAT(GetAlwaysAllowedOrigins(&prefs_), ElementsAre(beta));
  EXPECT_THAT(GetAlwaysDisallowedOrigins(&prefs_), ElementsAre(alpha));
  EXPECT_FALSE(IsOriginAlwaysAllowed(&prefs_, alpha));
  EXPECT_TRUE(IsOriginAlwaysDisallowed(&prefs_, alpha));
  EXPECT_TRUE(IsOriginAlwaysAllowed(&prefs_, beta));
}

TEST_F(AgentPrefsTest, PerAgentPinningDefaultsAndUpdates) {
  EXPECT_TRUE(IsAgentPinned(&prefs_, "agent-a"));
  EXPECT_TRUE(IsAgentPinned(&prefs_, "agent-b"));
  EXPECT_TRUE(IsAgentPinned(&prefs_, ""));

  // Empty extension ID is a no-op.
  SetAgentPinned(&prefs_, "", false);
  EXPECT_TRUE(prefs_.GetList(kAgentsUnpinnedExtensionIds).empty());

  // Unpinning is idempotent and does not insert duplicate IDs.
  SetAgentPinned(&prefs_, "agent-a", false);
  SetAgentPinned(&prefs_, "agent-a", false);
  EXPECT_FALSE(IsAgentPinned(&prefs_, "agent-a"));
  EXPECT_TRUE(IsAgentPinned(&prefs_, "agent-b"));
  EXPECT_EQ(1u, prefs_.GetList(kAgentsUnpinnedExtensionIds).size());

  // Re-pinning removes the ID from the unpinned list.
  SetAgentPinned(&prefs_, "agent-a", true);
  EXPECT_TRUE(IsAgentPinned(&prefs_, "agent-a"));
  EXPECT_TRUE(prefs_.GetList(kAgentsUnpinnedExtensionIds).empty());

  // Toggle flips pin state back and forth.
  ToggleAgentPinned(&prefs_, "agent-b");
  EXPECT_FALSE(IsAgentPinned(&prefs_, "agent-b"));
  ToggleAgentPinned(&prefs_, "agent-b");
  EXPECT_TRUE(IsAgentPinned(&prefs_, "agent-b"));
}

}  // namespace
}  // namespace agents::prefs
