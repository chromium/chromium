// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tabs/model/ios_chrome_synced_tab_delegate.h"

#import <memory>
#import <optional>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/time/time.h"
#import "base/uuid.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/public/saved_tab_group_tab.h"
#import "components/saved_tab_groups/public/types.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/sessions/core/session_id.h"
#import "components/sync/base/collaboration_id.h"
#import "components/sync/protocol/sync_enums.pb.h"
#import "components/sync_sessions/sync_sessions_client.h"
#import "components/sync_sessions/test_synced_window_delegates_getter.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

using IOSChromeSyncedTabDelegateTest = PlatformTest;

// The minimum time between two sync updates of `last_active_time` when the tab
// hasn't changed.
constexpr base::TimeDelta kSyncActiveTimeThreshold = base::Minutes(10);

// Regression test for crbug.com/980841: Verifies that the browser does not
// crash if the pending item is null.
TEST_F(IOSChromeSyncedTabDelegateTest, ShouldHandleNullItem) {
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->SetPendingItemIndex(0);

  ASSERT_EQ(0, navigation_manager->GetPendingItemIndex());
  ASSERT_EQ(nullptr, navigation_manager->GetPendingItem());

  web::FakeWebState web_state;
  const SessionID window_id = SessionID::NewUnique();
  web_state.SetNavigationManager(std::move(navigation_manager));
  IOSChromeSyncedTabDelegate::CreateForWebState(&web_state, window_id);

  IOSChromeSyncedTabDelegate* tab_delegate =
      IOSChromeSyncedTabDelegate::FromWebState(&web_state);

  EXPECT_EQ(GURL(), tab_delegate->GetVirtualURLAtIndex(0));
}

// Tests that GetLastActiveTime() is returning the cached value if less time
// than a threshold has passed, and is returning the WebState last active time
// if more time has passed.
TEST_F(IOSChromeSyncedTabDelegateTest, CachedLastActiveTime) {
  web::FakeWebState web_state;
  const SessionID window_id = SessionID::NewUnique();
  IOSChromeSyncedTabDelegate::CreateForWebState(&web_state, window_id);

  IOSChromeSyncedTabDelegate* tab_delegate =
      IOSChromeSyncedTabDelegate::FromWebState(&web_state);

  base::Time original_time = base::Time::Now();
  web_state.SetLastActiveTime(original_time);

  EXPECT_EQ(original_time, tab_delegate->GetLastActiveTime());

  // If not enough time has passed, the cached time should be returned.
  base::Time before_threshold =
      original_time + kSyncActiveTimeThreshold - base::Minutes(1);
  web_state.SetLastActiveTime(before_threshold);
  EXPECT_EQ(original_time, tab_delegate->GetLastActiveTime());

  // After the threshold has passed, the new value should be returned.
  base::Time after_threshold =
      original_time + kSyncActiveTimeThreshold + base::Minutes(1);
  web_state.SetLastActiveTime(after_threshold);
  EXPECT_EQ(after_threshold, tab_delegate->GetLastActiveTime());
}

// Tests that the resetting the cached value of last_active_time allows to
// return the value from the WebState even if less time than the threshold has
// passed.
TEST_F(IOSChromeSyncedTabDelegateTest, ResetCachedLastActiveTime) {
  web::FakeWebState web_state;
  const SessionID window_id = SessionID::NewUnique();
  IOSChromeSyncedTabDelegate::CreateForWebState(&web_state, window_id);

  IOSChromeSyncedTabDelegate* tab_delegate =
      IOSChromeSyncedTabDelegate::FromWebState(&web_state);

  base::Time original_time = base::Time::Now();
  web_state.SetLastActiveTime(original_time);

  EXPECT_EQ(original_time, tab_delegate->GetLastActiveTime());

  tab_delegate->ResetCachedLastActiveTime();

  // Even if the threshold is not passed, the cached value has been reset so the
  // new time should be returned.
  base::Time before_threshold =
      original_time + kSyncActiveTimeThreshold - base::Minutes(1);
  web_state.SetLastActiveTime(before_threshold);
  EXPECT_EQ(before_threshold, tab_delegate->GetLastActiveTime());
}

class FakeSyncSessionsClient : public sync_sessions::SyncSessionsClient {
 public:
  FakeSyncSessionsClient() = default;
  ~FakeSyncSessionsClient() override = default;

  sync_sessions::SessionSyncPrefs* GetSessionSyncPrefs() override {
    return nullptr;
  }
  syncer::RepeatingDataTypeStoreFactory GetStoreFactory() override {
    return syncer::RepeatingDataTypeStoreFactory();
  }
  void ClearAllOnDemandFavicons() override {}
  bool ShouldSyncURL(const GURL& url) const override { return true; }
  bool IsRecentLocalCacheGuid(const std::string& cache_guid) const override {
    return true;
  }
  sync_sessions::SyncedWindowDelegatesGetter* GetSyncedWindowDelegatesGetter()
      override {
    return &window_delegates_getter_;
  }
  sync_sessions::LocalSessionEventRouter* GetLocalSessionEventRouter()
      override {
    return nullptr;
  }
  base::WeakPtr<SyncSessionsClient> AsWeakPtr() override { return nullptr; }
  std::optional<std::string> GetSessionDisplayNameFromDeviceInfo(
      const std::string& session_tag) const override {
    return std::nullopt;
  }

  sync_sessions::TestSyncedWindowDelegatesGetter window_delegates_getter_;
};

TEST_F(IOSChromeSyncedTabDelegateTest, ShouldSync) {
  // Create a navigation entry (so that there's something to sync).
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->AddItem(GURL("https://example.com/"),
                              ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* navigation_item = navigation_manager->GetItemAtIndex(0);
  navigation_manager->SetLastCommittedItem(navigation_item);

  // Create a WebState aka "a tab".
  web::FakeWebState web_state;
  web_state.SetNavigationManager(std::move(navigation_manager));
  web_state.SetNavigationItemCount(1);
  const SessionID window_id = SessionID::NewUnique();
  IOSChromeSyncedTabDelegate::CreateForWebState(&web_state, window_id);

  IOSChromeSyncedTabDelegate* tab_delegate =
      IOSChromeSyncedTabDelegate::FromWebState(&web_state);

  FakeSyncSessionsClient client;
  // If the window is not known, it shouldn't sync.
  EXPECT_FALSE(tab_delegate->ShouldSync(&client));

  client.window_delegates_getter_.AddWindow(
      sync_pb::SyncEnums_BrowserType_TYPE_TABBED, window_id);
  EXPECT_TRUE(tab_delegate->ShouldSync(&client));
}

// Deterministic UUID literals used across saved tab group tests.
constexpr char kGroupGuid[] = "11111111-1111-1111-1111-111111111111";
constexpr char kSecondGroupGuid[] = "22222222-2222-2222-2222-222222222222";
constexpr char kThirdGroupGuid[] = "33333333-3333-3333-3333-333333333333";
constexpr char kFourthGroupGuid[] = "55555555-5555-5555-5555-555555555555";
constexpr char kFifthGroupGuid[] = "66666666-6666-6666-6666-666666666666";
constexpr char kTabGuid[] = "44444444-4444-4444-4444-444444444444";

// Creates a saved tab group containing a single tab with `tab_guid` mapped to
// `local_tab_id`.
tab_groups::SavedTabGroup CreateSavedGroupWithTab(
    std::string_view group_guid_str,
    std::optional<tab_groups::LocalTabGroupID> local_group_id,
    tab_groups::LocalTabID local_tab_id,
    base::Uuid tab_guid = base::Uuid::ParseLowercase(kTabGuid)) {
  const base::Uuid group_guid = base::Uuid::ParseLowercase(group_guid_str);
  tab_groups::SavedTabGroup group(u"Group", tab_groups::TabGroupColorId::kBlue,
                                  /*urls=*/{}, /*position=*/std::nullopt,
                                  group_guid, local_group_id);
  tab_groups::SavedTabGroupTab saved_tab(GURL("https://example.com/"),
                                         u"Example", group_guid, /*position=*/0,
                                         std::move(tab_guid), local_tab_id);
  group.AddTabLocally(saved_tab);
  return group;
}

class IOSChromeSyncedTabDelegateSavedTabGuidTest : public PlatformTest {
 protected:
  IOSChromeSyncedTabDelegateSavedTabGuidTest()
      : web_state_(web::WebStateID::NewUnique()) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<tab_groups::MockTabGroupSyncService>>));
    profile_ = std::move(builder).Build();
    mock_service_ = static_cast<tab_groups::MockTabGroupSyncService*>(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
    web_state_.SetBrowserState(profile_.get());
    IOSChromeSyncedTabDelegate::CreateForWebState(&web_state_,
                                                  SessionID::NewUnique());
  }

  IOSChromeSyncedTabDelegate* tab_delegate() {
    return IOSChromeSyncedTabDelegate::FromWebState(&web_state_);
  }

  // Task environment required by `TestProfileIOS`.
  web::WebTaskEnvironment task_environment_;
  // Regular test profile owning `mock_service_`.
  std::unique_ptr<TestProfileIOS> profile_;
  // Non-owning pointer to the mock `TabGroupSyncService` attached to
  // `profile_`.
  raw_ptr<tab_groups::MockTabGroupSyncService> mock_service_;
  // Default realized `WebState` attached to `profile_` with an
  // `IOSChromeSyncedTabDelegate` installed.
  web::FakeWebState web_state_;
};

// Tests that GetSavedTabGuid() returns the matching saved tab GUID when the
// tab belongs to an active, open, non-shared saved tab group.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsGuidForGroupedTab) {
  tab_groups::SavedTabGroup group =
      CreateSavedGroupWithTab(kGroupGuid, tab_groups::TabGroupId::GenerateNew(),
                              web_state_.GetUniqueIdentifier().identifier());
  EXPECT_CALL(*mock_service_, ReadAllGroups())
      .WillOnce(testing::Return(
          std::vector<const tab_groups::SavedTabGroup*>{&group}));

  EXPECT_EQ(base::Uuid::ParseLowercase(kTabGuid),
            tab_delegate()->GetSavedTabGuid());
}

// Tests that GetSavedTabGuid() returns the matching saved tab GUID for an
// unrealized placeholder WebState without requiring realization.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsGuidForUnrealizedTab) {
  web_state_.SetIsRealized(false);
  ASSERT_TRUE(tab_delegate()->IsPlaceholderTab());

  tab_groups::SavedTabGroup group =
      CreateSavedGroupWithTab(kGroupGuid, tab_groups::TabGroupId::GenerateNew(),
                              web_state_.GetUniqueIdentifier().identifier());
  EXPECT_CALL(*mock_service_, ReadAllGroups())
      .WillOnce(testing::Return(
          std::vector<const tab_groups::SavedTabGroup*>{&group}));

  EXPECT_EQ(base::Uuid::ParseLowercase(kTabGuid),
            tab_delegate()->GetSavedTabGuid());
  EXPECT_FALSE(web_state_.IsRealized());
}

// Tests that GetSavedTabGuid() returns std::nullopt when no saved tab group
// contains the tab's local identifier.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsNulloptForUngroupedTab) {
  tab_groups::SavedTabGroup group = CreateSavedGroupWithTab(
      kGroupGuid, tab_groups::TabGroupId::GenerateNew(),
      web_state_.GetUniqueIdentifier().identifier() + 1);
  EXPECT_CALL(*mock_service_, ReadAllGroups())
      .WillOnce(testing::Return(
          std::vector<const tab_groups::SavedTabGroup*>{&group}));

  EXPECT_EQ(std::nullopt, tab_delegate()->GetSavedTabGuid());
}

// Tests that GetSavedTabGuid() skips shared, archived, and locally unmapped
// saved tab groups even when they contain the tab's local identifier.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_SkipsSharedArchivedAndUnmappedGroups) {
  const tab_groups::LocalTabID local_tab_id =
      web_state_.GetUniqueIdentifier().identifier();

  tab_groups::SavedTabGroup shared_group = CreateSavedGroupWithTab(
      kGroupGuid, tab_groups::TabGroupId::GenerateNew(), local_tab_id);
  shared_group.SetCollaborationId(syncer::CollaborationId("collab"));

  tab_groups::SavedTabGroup archived_group = CreateSavedGroupWithTab(
      kSecondGroupGuid, tab_groups::TabGroupId::GenerateNew(), local_tab_id);
  archived_group.SetArchivalTime(base::Time::Now());

  tab_groups::SavedTabGroup unmapped_group = CreateSavedGroupWithTab(
      kThirdGroupGuid, /*local_group_id=*/std::nullopt, local_tab_id);

  EXPECT_CALL(*mock_service_, ReadAllGroups())
      .WillOnce(testing::Return(std::vector<const tab_groups::SavedTabGroup*>{
          &shared_group, &archived_group, &unmapped_group}));

  EXPECT_EQ(std::nullopt, tab_delegate()->GetSavedTabGuid());
}

// Tests that GetSavedTabGuid() continues scanning past ineligible and
// non-matching groups to return a later eligible match.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ContinuesPastIneligibleAndNonMatchingGroups) {
  const tab_groups::LocalTabID local_tab_id =
      web_state_.GetUniqueIdentifier().identifier();

  tab_groups::SavedTabGroup shared_group = CreateSavedGroupWithTab(
      kGroupGuid, tab_groups::TabGroupId::GenerateNew(), local_tab_id);
  shared_group.SetCollaborationId(syncer::CollaborationId("collab"));

  tab_groups::SavedTabGroup archived_group = CreateSavedGroupWithTab(
      kSecondGroupGuid, tab_groups::TabGroupId::GenerateNew(), local_tab_id);
  archived_group.SetArchivalTime(base::Time::Now());

  tab_groups::SavedTabGroup unmapped_group = CreateSavedGroupWithTab(
      kThirdGroupGuid, /*local_group_id=*/std::nullopt, local_tab_id);

  tab_groups::SavedTabGroup other_tab_group = CreateSavedGroupWithTab(
      kFourthGroupGuid, tab_groups::TabGroupId::GenerateNew(),
      local_tab_id + 1);

  tab_groups::SavedTabGroup eligible_group = CreateSavedGroupWithTab(
      kFifthGroupGuid, tab_groups::TabGroupId::GenerateNew(), local_tab_id);

  EXPECT_CALL(*mock_service_, ReadAllGroups())
      .WillOnce(testing::Return(std::vector<const tab_groups::SavedTabGroup*>{
          &shared_group, &archived_group, &unmapped_group, &other_tab_group,
          &eligible_group}));

  EXPECT_EQ(base::Uuid::ParseLowercase(kTabGuid),
            tab_delegate()->GetSavedTabGuid());
}

// Tests that GetSavedTabGuid() returns std::nullopt when the matching saved
// tab has an invalid GUID.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsNulloptForInvalidTabGuid) {
  tab_groups::SavedTabGroup group = CreateSavedGroupWithTab(
      kGroupGuid, tab_groups::TabGroupId::GenerateNew(),
      web_state_.GetUniqueIdentifier().identifier(), base::Uuid());
  EXPECT_CALL(*mock_service_, ReadAllGroups())
      .WillOnce(testing::Return(
          std::vector<const tab_groups::SavedTabGroup*>{&group}));

  EXPECT_EQ(std::nullopt, tab_delegate()->GetSavedTabGuid());
}

// Tests that GetSavedTabGuid() returns std::nullopt when TabGroupSyncService
// is unavailable for the profile.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsNulloptWhenServiceMissing) {
  std::unique_ptr<TestProfileIOS> profile_without_service =
      TestProfileIOS::Builder().Build();
  web_state_.SetBrowserState(profile_without_service.get());

  EXPECT_EQ(std::nullopt, tab_delegate()->GetSavedTabGuid());
  web_state_.SetBrowserState(profile_.get());
}

// Tests that GetSavedTabGuid() returns std::nullopt without querying
// TabGroupSyncService when the WebState belongs to an off-the-record profile.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsNulloptForOffTheRecordProfile) {
  web_state_.SetBrowserState(profile_->GetOffTheRecordProfile());

  EXPECT_CALL(*mock_service_, ReadAllGroups()).Times(0);

  EXPECT_EQ(std::nullopt, tab_delegate()->GetSavedTabGuid());
}

// Tests that GetSavedTabGuid() returns std::nullopt without querying
// TabGroupSyncService when the WebState has no attached BrowserState.
TEST_F(IOSChromeSyncedTabDelegateSavedTabGuidTest,
       GetSavedTabGuid_ReturnsNulloptWithoutBrowserState) {
  web_state_.SetBrowserState(nullptr);

  EXPECT_CALL(*mock_service_, ReadAllGroups()).Times(0);

  EXPECT_EQ(std::nullopt, tab_delegate()->GetSavedTabGuid());
}

}  // namespace
