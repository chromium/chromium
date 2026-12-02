// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/tab_group/coordinator/tab_group_indicator_mediator.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/check.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "base/observer_list.h"
#import "base/strings/sys_string_conversions.h"
#import "base/uuid.h"
#import "components/collaboration/public/collaboration_flow_entry_point.h"
#import "components/collaboration/test_support/mock_collaboration_service.h"
#import "components/data_sharing/test_support/mock_data_sharing_service.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/public/saved_tab_group_tab.h"
#import "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#import "components/sync/base/collaboration_id.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/share_kit/model/test_share_kit_service.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/web_state_list_builder_from_description.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_action_type.h"
#import "ios/chrome/browser/toolbar/tab_group/coordinator/tab_group_indicator_mediator_delegate.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_consumer.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Fake `TabGroupIndicatorMediatorDelegate` that records confirmation requests
// and dismissals for `TabGroupIndicatorMediator` tests.
@interface FakeTabGroupIndicatorMediatorDelegate
    : NSObject <TabGroupIndicatorMediatorDelegate>
@property(nonatomic, assign) int dismissConfirmationCount;
@property(nonatomic, assign) int showConfirmationCount;
@property(nonatomic, assign) TabGroupActionType lastConfirmationActionType;
@property(nonatomic, assign) base::WeakPtr<const TabGroup>
    lastConfirmationGroup;
@property(nonatomic, assign) int startLeaveOrDeleteCount;
@property(nonatomic, assign) TabGroupActionType lastLeaveOrDeleteActionType;
@property(nonatomic, assign) base::WeakPtr<const TabGroup>
    lastLeaveOrDeleteGroup;
@end

@implementation FakeTabGroupIndicatorMediatorDelegate

#pragma mark - TabGroupIndicatorMediatorDelegate

- (void)showTabGroupIndicatorEditionForGroup:
    (base::WeakPtr<const TabGroup>)tabGroup {
  // No-op.
}

- (void)showRecentActivityForGroup:(base::WeakPtr<const TabGroup>)tabGroup {
  // No-op.
}

- (void)
    showTabGroupIndicatorConfirmationForAction:(TabGroupActionType)actionType
                                         group:(base::WeakPtr<const TabGroup>)
                                                   tabGroup {
  self.showConfirmationCount++;
  self.lastConfirmationActionType = actionType;
  self.lastConfirmationGroup = tabGroup;
}

- (void)startLeaveOrDeleteSharedGroup:(base::WeakPtr<const TabGroup>)tabGroup
                            forAction:(TabGroupActionType)actionType {
  self.startLeaveOrDeleteCount++;
  self.lastLeaveOrDeleteActionType = actionType;
  self.lastLeaveOrDeleteGroup = tabGroup;
}

- (void)dismissTabGroupConfirmation {
  self.dismissConfirmationCount++;
}

- (void)showTabGroupIndicatorSnackbarAfterClosingGroup {
  // No-op.
}

- (void)showIPHForSharedTabGroupForegrounded {
  // No-op.
}

- (void)
    shareOrManageTabGroup:(const TabGroup*)tabGroup
               entryPoint:
                   (collaboration::CollaborationServiceShareOrManageEntryPoint)
                       entryPoint {
  // No-op.
}

- (id<FacePileProviding>)facePileProviderForGroupID:
    (const std::string&)groupID {
  return nil;
}

@end

namespace {

constexpr char kCollaborationId[] = "collab_id";

// `FakeTabGroupSyncService` subclass that lets tests trigger `OnInitialized()`
// after the mediator's delegate is configured.
class TestTabGroupSyncService : public tab_groups::FakeTabGroupSyncService {
 public:
  void AddObserver(Observer* observer) override {
    test_observers_.AddObserver(observer);
    FakeTabGroupSyncService::AddObserver(observer);
  }

  void RemoveObserver(Observer* observer) override {
    test_observers_.RemoveObserver(observer);
    FakeTabGroupSyncService::RemoveObserver(observer);
  }

  // Re-emits `OnInitialized()` to currently registered observers.
  void NotifyInitialized() {
    for (auto& observer : test_observers_) {
      observer.OnInitialized();
    }
  }

 private:
  base::ObserverList<Observer> test_observers_;
};

class TabGroupIndicatorMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_.emplace(profile_.get());
    FullscreenBrowserAgent::CreateForBrowser(&*browser_);
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(&*browser_);
    FakeUrlLoadingBrowserAgent::InjectForBrowser(&*browser_);
    builder_.emplace(browser_->GetWebStateList());
    consumer_ = OCMProtocolMock(@protocol(TabGroupIndicatorConsumer));
    delegate_ = [[FakeTabGroupIndicatorMediatorDelegate alloc] init];
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    builder_.reset();
    browser_.reset();
    PlatformTest::TearDown();
  }

  // Builds the `WebStateList` from `description` and initializes `mediator_`.
  void CreateMediatorWithWebStateList(std::string_view description,
                                      bool incognito = false) {
    CHECK(builder_->BuildWebStateListFromDescription(description,
                                                     profile_.get()));
    mediator_ = [[TabGroupIndicatorMediator alloc]
        initWithTabGroupSyncService:incognito ? nullptr
                                              : &tab_group_sync_service_
                    shareKitService:&share_kit_service_
               collaborationService:&collaboration_service_
                 dataSharingService:&data_sharing_service_
             fullscreenBrowserAgent:FullscreenBrowserAgent::FromBrowser(
                                        &*browser_)
                           consumer:consumer_
                       webStateList:browser_->GetWebStateList()
                          URLLoader:UrlLoadingBrowserAgent::FromBrowser(
                                        &*browser_)
                     featureTracker:&tracker_
                          incognito:incognito];
    mediator_.delegate = delegate_;
  }

  // Registers `tab_group` in `tab_group_sync_service_` with an optional
  // `collaboration_id`.
  void AddSavedGroupForLocalGroup(
      const TabGroup* tab_group,
      std::optional<syncer::CollaborationId> collaboration_id = std::nullopt) {
    base::Uuid saved_tab_group_id = base::Uuid::GenerateRandomV4();
    std::vector<tab_groups::SavedTabGroupTab> saved_tabs;
    WebStateList* web_state_list = browser_->GetWebStateList();
    for (int index : tab_group->range()) {
      web::WebState* web_state = web_state_list->GetWebStateAt(index);
      saved_tabs.emplace_back(
          web_state->GetVisibleURL(), web_state->GetTitle(), saved_tab_group_id,
          std::make_optional(index - tab_group->range().range_begin()),
          std::nullopt, web_state->GetUniqueIdentifier().identifier());
    }
    tab_groups::SavedTabGroup saved_group(
        base::SysNSStringToUTF16(tab_group->GetRawTitle()),
        tab_group->visual_data().color(), saved_tabs, std::nullopt,
        saved_tab_group_id, tab_group->tab_group_id());
    if (collaboration_id.has_value()) {
      saved_group.SetCollaborationId(collaboration_id);
    }
    tab_group_sync_service_.AddGroup(saved_group);
  }

  // Registers `tab_group` in `tab_group_sync_service_` and migrates it to
  // shared.
  void MakeGroupShared(const TabGroup* tab_group) {
    AddSavedGroupForLocalGroup(tab_group);
    tab_group_sync_service_.MakeTabGroupShared(
        tab_group->tab_group_id(), syncer::CollaborationId(kCollaborationId),
        base::DoNothing());
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  TestTabGroupSyncService tab_group_sync_service_;
  testing::NiceMock<collaboration::MockCollaborationService>
      collaboration_service_;
  testing::NiceMock<data_sharing::MockDataSharingService> data_sharing_service_;
  TestShareKitService share_kit_service_{nullptr, nullptr, nullptr, nullptr};
  testing::NiceMock<feature_engagement::test::MockTracker> tracker_;
  std::optional<TestBrowser> browser_;
  std::optional<WebStateListBuilderFromDescription> builder_;
  id<TabGroupIndicatorConsumer> consumer_;
  FakeTabGroupIndicatorMediatorDelegate* delegate_;
  TabGroupIndicatorMediator* mediator_;
};

// Tests that `ungroupTabGroup:` ungroups the target group when it is active.
TEST_F(TabGroupIndicatorMediatorTest,
       UngroupTabGroupSucceedsWhenGroupIsActive) {
  CreateMediatorWithWebStateList("| [ 0 a* b ] [ 1 c d ] e");
  base::WeakPtr<const TabGroup> group0 =
      builder_->GetTabGroupForIdentifier('0')->GetWeakPtr();

  [mediator_ ungroupTabGroup:group0.get()];

  EXPECT_FALSE(group0);
  EXPECT_EQ("| a* b [ 1 c d ] e", builder_->GetWebStateListDescription());
}

// Tests that `ungroupTabGroup:` is a no-op when a different group is active.
TEST_F(TabGroupIndicatorMediatorTest,
       UngroupTabGroupIgnoredWhenDifferentGroupIsActive) {
  CreateMediatorWithWebStateList("| [ 0 a b ] [ 1 c* d ] e");
  base::WeakPtr<const TabGroup> group0 =
      builder_->GetTabGroupForIdentifier('0')->GetWeakPtr();

  [mediator_ ungroupTabGroup:group0.get()];

  EXPECT_TRUE(group0);
  EXPECT_EQ("| [ 0 a b ] [ 1 c* d ] e", builder_->GetWebStateListDescription());
  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that `ungroupTabGroup:` is a no-op when the target group is no longer
// valid.
TEST_F(TabGroupIndicatorMediatorTest,
       UngroupTabGroupIgnoredWhenGroupInvalidated) {
  CreateMediatorWithWebStateList("| [ 0 a b ] [ 1 c* d ] e");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');
  base::WeakPtr<const TabGroup> group0 = raw_group0->GetWeakPtr();
  browser_->GetWebStateList()->DeleteGroup(raw_group0);
  ASSERT_FALSE(group0);

  [mediator_ ungroupTabGroup:group0.get()];

  EXPECT_EQ("| a b [ 1 c* d ] e", builder_->GetWebStateListDescription());
  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that local ungroup operations are ignored once the group is shared.
TEST_F(TabGroupIndicatorMediatorTest, UngroupTabGroupIgnoredWhenGroupIsShared) {
  CreateMediatorWithWebStateList("| [ 0 a* b ] [ 1 c d ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');
  base::WeakPtr<const TabGroup> group0 = raw_group0->GetWeakPtr();
  MakeGroupShared(raw_group0);
  delegate_.dismissConfirmationCount = 0;

  [mediator_ ungroupTabGroup:group0.get()];
  [mediator_ ungroup];

  EXPECT_TRUE(group0);
  EXPECT_EQ("| [ 0 a* b ] [ 1 c d ]", builder_->GetWebStateListDescription());
  EXPECT_EQ(0, delegate_.showConfirmationCount);
  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that `deleteTabGroup:` closes tabs and deletes the active target group.
TEST_F(TabGroupIndicatorMediatorTest, DeleteTabGroupSucceedsWhenGroupIsActive) {
  CreateMediatorWithWebStateList("| [ 0 a* b ] [ 1 c d ] e");
  base::WeakPtr<const TabGroup> group0 =
      builder_->GetTabGroupForIdentifier('0')->GetWeakPtr();
  const TabGroup* group1 = builder_->GetTabGroupForIdentifier('1');

  [mediator_ deleteTabGroup:group0.get()];

  EXPECT_FALSE(group0);
  EXPECT_EQ(3, browser_->GetWebStateList()->count());
  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_TRUE(browser_->GetWebStateList()->ContainsGroup(group1));
}

// Tests that `deleteTabGroup:` is a no-op when a different group is active.
TEST_F(TabGroupIndicatorMediatorTest,
       DeleteTabGroupIgnoredWhenDifferentGroupIsActive) {
  CreateMediatorWithWebStateList("| [ 0 a b ] [ 1 c* d ] e");
  base::WeakPtr<const TabGroup> group0 =
      builder_->GetTabGroupForIdentifier('0')->GetWeakPtr();

  [mediator_ deleteTabGroup:group0.get()];

  EXPECT_TRUE(group0);
  EXPECT_EQ("| [ 0 a b ] [ 1 c* d ] e", builder_->GetWebStateListDescription());
  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that `deleteTabGroup:` is a no-op when the target group is invalidated.
TEST_F(TabGroupIndicatorMediatorTest,
       DeleteTabGroupIgnoredWhenGroupInvalidated) {
  CreateMediatorWithWebStateList("| [ 0 a b ] [ 1 c* d ] e");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');
  base::WeakPtr<const TabGroup> group0 = raw_group0->GetWeakPtr();
  CloseAllWebStatesInGroup(*browser_->GetWebStateList(), raw_group0,
                           WebStateList::ClosingReason::kUserAction);
  ASSERT_FALSE(group0);
  const int count_after_close = browser_->GetWebStateList()->count();

  [mediator_ deleteTabGroup:group0.get()];

  EXPECT_EQ(count_after_close, browser_->GetWebStateList()->count());
  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
}

// Tests that local delete operations are ignored once the group is shared.
TEST_F(TabGroupIndicatorMediatorTest, DeleteTabGroupIgnoredWhenGroupIsShared) {
  CreateMediatorWithWebStateList("| [ 0 a* b ] [ 1 c d ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');
  base::WeakPtr<const TabGroup> group0 = raw_group0->GetWeakPtr();
  MakeGroupShared(raw_group0);
  delegate_.dismissConfirmationCount = 0;

  [mediator_ deleteTabGroup:group0.get()];
  [mediator_ deleteGroup];

  EXPECT_TRUE(group0);
  EXPECT_EQ("| [ 0 a* b ] [ 1 c d ]", builder_->GetWebStateListDescription());
  EXPECT_EQ(0, delegate_.showConfirmationCount);
  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that mutator actions forward the active group's `WeakPtr` and action
// type to the delegate.
TEST_F(TabGroupIndicatorMediatorTest,
       MutatorRequestsConfirmationForActiveGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');

  [mediator_ ungroup];
  EXPECT_EQ(1, delegate_.showConfirmationCount);
  EXPECT_EQ(TabGroupActionType::kUngroupTabGroup,
            delegate_.lastConfirmationActionType);
  EXPECT_EQ(raw_group0, delegate_.lastConfirmationGroup.get());

  [mediator_ deleteGroup];
  EXPECT_EQ(2, delegate_.showConfirmationCount);
  EXPECT_EQ(TabGroupActionType::kDeleteTabGroup,
            delegate_.lastConfirmationActionType);
  EXPECT_EQ(raw_group0, delegate_.lastConfirmationGroup.get());

  MakeGroupShared(raw_group0);

  [mediator_ leaveSharedGroup];
  EXPECT_EQ(1, delegate_.startLeaveOrDeleteCount);
  EXPECT_EQ(TabGroupActionType::kLeaveSharedTabGroup,
            delegate_.lastLeaveOrDeleteActionType);
  EXPECT_EQ(raw_group0, delegate_.lastLeaveOrDeleteGroup.get());

  [mediator_ deleteSharedGroup];
  EXPECT_EQ(2, delegate_.startLeaveOrDeleteCount);
  EXPECT_EQ(TabGroupActionType::kDeleteSharedTabGroup,
            delegate_.lastLeaveOrDeleteActionType);
  EXPECT_EQ(raw_group0, delegate_.lastLeaveOrDeleteGroup.get());
}

// Tests that confirmation is dismissed when switching to a tab in a different
// group.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenActiveTabSwitchesToDifferentGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* ] [ 1 b ]");

  browser_->GetWebStateList()->ActivateWebStateAt(1);

  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is dismissed when switching to an ungrouped tab.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenActiveTabSwitchesToUngroupedTab) {
  CreateMediatorWithWebStateList("| [ 0 a* ] b");

  browser_->GetWebStateList()->ActivateWebStateAt(1);

  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is dismissed when the sole tab in the active group
// closes and another group becomes active.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenSoleTabInGroupClosesActivatingOtherGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* ] [ 1 b ]");

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is dismissed when closing the last tab in the browser
// leaves `new_active_web_state == nullptr`.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenLastTabInBrowserCloses) {
  CreateMediatorWithWebStateList("| [ 0 a* ]");

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  EXPECT_EQ(0, browser_->GetWebStateList()->count());
  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is dismissed when the active tab is removed from its
// group.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenActiveTabRemovedFromGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* b ]");

  browser_->GetWebStateList()->RemoveFromGroups({0});

  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is not dismissed when switching tabs within the same
// group or modifying an unrelated group.
TEST_F(TabGroupIndicatorMediatorTest,
       DoesNotDismissConfirmationWhenStayingInSameGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* b ] [ 1 c d ]");

  browser_->GetWebStateList()->ActivateWebStateAt(1);
  browser_->GetWebStateList()->CloseWebStateAt(
      3, WebStateList::ClosingReason::kUserAction);
  browser_->GetWebStateList()->RemoveFromGroups({2});

  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is dismissed when the active group migrates to
// shared.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenActiveGroupMigratesToShared) {
  CreateMediatorWithWebStateList("| [ 0 a* ] [ 1 b ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');

  MakeGroupShared(raw_group0);

  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is not dismissed when an inactive group migrates to
// shared.
TEST_F(TabGroupIndicatorMediatorTest,
       DoesNotDismissConfirmationWhenInactiveGroupMigratesToShared) {
  CreateMediatorWithWebStateList("| [ 0 a* ] [ 1 b ]");
  const TabGroup* raw_group1 = builder_->GetTabGroupForIdentifier('1');

  MakeGroupShared(raw_group1);

  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that confirmation is dismissed when sync initializes and the active
// group is already shared.
TEST_F(TabGroupIndicatorMediatorTest,
       DismissesConfirmationWhenSyncInitializesWithSharedActiveGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');
  AddSavedGroupForLocalGroup(raw_group0,
                             syncer::CollaborationId(kCollaborationId));

  tab_group_sync_service_.NotifyInitialized();

  EXPECT_EQ(1, delegate_.dismissConfirmationCount);
}

// Tests that shared mutator actions are ignored when the active group is not
// shared.
TEST_F(TabGroupIndicatorMediatorTest,
       SharedMutatorActionsIgnoredWhenGroupIsNotShared) {
  CreateMediatorWithWebStateList("| [ 0 a* ]");

  [mediator_ deleteSharedGroup];
  [mediator_ leaveSharedGroup];

  EXPECT_EQ(0, delegate_.startLeaveOrDeleteCount);
}

// Tests that `isActiveSharedTabGroup:` reflects active, shared, and connected
// state.
TEST_F(TabGroupIndicatorMediatorTest,
       IsActiveSharedTabGroupChecksActiveAndSharedState) {
  CreateMediatorWithWebStateList("| [ 0 a* ] [ 1 b ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');

  EXPECT_FALSE([mediator_ isActiveSharedTabGroup:raw_group0]);

  MakeGroupShared(raw_group0);
  EXPECT_TRUE([mediator_ isActiveSharedTabGroup:raw_group0]);

  browser_->GetWebStateList()->ActivateWebStateAt(1);
  EXPECT_FALSE([mediator_ isActiveSharedTabGroup:raw_group0]);

  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_TRUE([mediator_ isActiveSharedTabGroup:raw_group0]);

  [mediator_ disconnect];
  EXPECT_FALSE([mediator_ isActiveSharedTabGroup:raw_group0]);
}

// Tests that confirmation is not dismissed when sync initializes and the active
// group is local.
TEST_F(TabGroupIndicatorMediatorTest,
       DoesNotDismissConfirmationWhenSyncInitializesWithLocalActiveGroup) {
  CreateMediatorWithWebStateList("| [ 0 a* ]");
  const TabGroup* raw_group0 = builder_->GetTabGroupForIdentifier('0');
  AddSavedGroupForLocalGroup(raw_group0);

  tab_group_sync_service_.NotifyInitialized();

  EXPECT_EQ(0, delegate_.dismissConfirmationCount);
}

// Tests that target-bound actions are no-ops when the active tab is ungrouped
// or the mediator has been disconnected.
TEST_F(TabGroupIndicatorMediatorTest,
       ActionsIgnoredWhenActiveTabUngroupedOrDisconnected) {
  CreateMediatorWithWebStateList("| [ 0 a ] b*");
  base::WeakPtr<const TabGroup> group0 =
      builder_->GetTabGroupForIdentifier('0')->GetWeakPtr();

  [mediator_ ungroupTabGroup:group0.get()];
  [mediator_ deleteTabGroup:group0.get()];
  EXPECT_TRUE(group0);
  EXPECT_EQ("| [ 0 a ] b*", builder_->GetWebStateListDescription());

  browser_->GetWebStateList()->ActivateWebStateAt(0);
  [mediator_ disconnect];
  [mediator_ ungroupTabGroup:group0.get()];
  [mediator_ deleteTabGroup:group0.get()];
  EXPECT_TRUE(group0);
  EXPECT_EQ("| [ 0 a* ] b", builder_->GetWebStateListDescription());
}

// Tests that ungrouping works in incognito mode when `tabGroupSyncService` is
// nullptr.
TEST_F(TabGroupIndicatorMediatorTest,
       IncognitoUngroupSucceedsWithoutSyncService) {
  CreateMediatorWithWebStateList("| [ 0 a* b ]", /*incognito=*/true);
  base::WeakPtr<const TabGroup> group0 =
      builder_->GetTabGroupForIdentifier('0')->GetWeakPtr();

  [mediator_ ungroup];
  EXPECT_EQ(1, delegate_.showConfirmationCount);
  EXPECT_EQ(group0.get(), delegate_.lastConfirmationGroup.get());

  [mediator_ ungroupTabGroup:group0.get()];
  EXPECT_FALSE(group0);
  EXPECT_EQ("| a* b", builder_->GetWebStateListDescription());
}

}  // namespace
