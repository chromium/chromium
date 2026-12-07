// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_coordinator.h"

#import "base/ios/block_types.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/data_sharing/public/features.h"
#import "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/data_sharing/model/data_sharing_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/share_kit/model/share_kit_service_factory.h"
#import "ios/chrome/browser/share_kit/model/test_share_kit_service.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mode_holder.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_action_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_action_type.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using tab_groups::TabGroupId;

namespace {

// Fake WebStateList delegate that attaches the required tab helper.
class TabGroupCoordinatorFakeWebStateListDelegate
    : public FakeWebStateListDelegate {
 public:
  TabGroupCoordinatorFakeWebStateListDelegate() {}
  ~TabGroupCoordinatorFakeWebStateListDelegate() override {}

  // WebStateListDelegate implementation.
  void WillAddWebState(web::WebState* web_state) override {
    SnapshotTabHelper::CreateForWebState(web_state);
    SnapshotSourceTabHelper::CreateForWebState(web_state);
  }
};

// Creates a test ShareKitService.
std::unique_ptr<KeyedService> BuildTestShareKitService(ProfileIOS& profile) {
  data_sharing::DataSharingService* data_sharing_service =
      data_sharing::DataSharingServiceFactory::GetForProfile(profile);
  TabGroupService* tab_group_service =
      TabGroupServiceFactory::GetForProfile(profile);

  return std::make_unique<TestShareKitService>(data_sharing_service, nullptr,
                                               nullptr, tab_group_service);
}

class TabGroupCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    // Create a TestProfileIOS with required services.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<tab_groups::FakeTabGroupSyncService>));
    builder.AddTestingFactory(ShareKitServiceFactory::GetInstance(),
                              base::BindOnce(&BuildTestShareKitService));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    tab_group_sync_service_ = static_cast<tab_groups::FakeTabGroupSyncService*>(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));

    browser_ = std::make_unique<TestBrowser>(
        profile_.get(),
        std::make_unique<TabGroupCoordinatorFakeWebStateListDelegate>());
    SnapshotBrowserAgent::CreateForBrowser(browser_.get());

    tab_groups_commands_handler_ =
        OCMProtocolMock(@protocol(TabGroupsCommands));
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:tab_groups_commands_handler_
                             forProtocol:@protocol(TabGroupsCommands)];

    base_view_controller_ = [[UIViewController alloc] init];

    // Create a group with one tab.
    tab_groups::TabGroupVisualData temporaryVisualData(
        u"Test group", tab_groups::TabGroupColorId::kCyan);
    WebStateList* web_state_list = browser_->GetWebStateList();
    web_state_list->InsertWebState(
        std::make_unique<web::FakeWebState>(web::WebStateID::NewUnique()),
        WebStateList::InsertionParams::Automatic().Activate());
    const TabGroup* group = web_state_list->CreateGroup(
        {0}, temporaryVisualData, TabGroupId::GenerateNew());

    // Make the group a SavedTabGroup in the TabGroupSyncService, if available.
    if (tab_group_sync_service_) {
      // Make a SavedTabGroupTab matching the first tab.
      base::Uuid saved_group_id = base::Uuid::GenerateRandomV4();
      web::WebStateID tab_id =
          web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();
      tab_groups::SavedTabGroupTab first_tab(
          GURL("http://example.com"), u"Some tab", saved_group_id,
          std::make_optional(0), base::Uuid::GenerateRandomV4(),
          tab_id.identifier());
      // Make a SavedTabGroup matching the first group.
      tab_groups::LocalTabGroupID local_group_id =
          web_state_list->GetGroupOfWebStateAt(0)->tab_group_id();
      tab_groups::SavedTabGroup saved_group(
          u"first title", tab_groups::TabGroupColorId::kBlue, {first_tab},
          std::make_optional(0), saved_group_id, local_group_id);
      // Add the SavedTabGroup to the TabGroupSyncService.
      tab_group_sync_service_->AddGroup(saved_group);
    }

    coordinator_ = [[TabGroupCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                          tabGroup:group];
    mode_holder_ = [[TabGridModeHolder alloc] initWithTabGridState:nil];
    coordinator_.modeHolder = mode_holder_;
  }

  void TearDown() override {
    [coordinator_ stop];
    [action_sheet_class_mock_ stopMocking];
    PlatformTest::TearDown();
  }

  // Stubs `ActionSheetCoordinator` to capture the destructive and cancel action
  // blocks of the confirmation without presenting UI.
  void StubActionSheetCoordinator() {
    action_sheet_class_mock_ = OCMClassMock([ActionSheetCoordinator class]);
    OCMStub([action_sheet_class_mock_ alloc])
        .andReturn(action_sheet_class_mock_);
    OCMStub([[action_sheet_class_mock_ ignoringNonObjectArgs]
                initWithBaseViewController:[OCMArg any]
                                   browser:nullptr
                                     title:[OCMArg any]
                                   message:[OCMArg any]
                                      rect:CGRectZero
                                      view:[OCMArg any]])
        .andReturn(action_sheet_class_mock_);
    OCMStub([action_sheet_class_mock_ alertController])
        .andReturn([UIAlertController
            alertControllerWithTitle:nil
                             message:nil
                      preferredStyle:UIAlertControllerStyleActionSheet]);
    OCMStub([action_sheet_class_mock_
                addItemWithTitle:[OCMArg any]
                          action:[OCMArg any]
                           style:UIAlertActionStyleDestructive])
        .andDo(^(NSInvocation* invocation) {
          void* raw_block = nullptr;
          [invocation getArgument:&raw_block atIndex:3];
          destructive_action_ = [(__bridge ProceduralBlock)raw_block copy];
        });
    OCMStub([action_sheet_class_mock_
                addItemWithTitle:[OCMArg any]
                          action:[OCMArg any]
                           style:UIAlertActionStyleCancel])
        .andDo(^(NSInvocation* invocation) {
          void* raw_block = nullptr;
          [invocation getArgument:&raw_block atIndex:3];
          cancel_action_ = [(__bridge ProceduralBlock)raw_block copy];
        });
    ActionSheetCoordinator* action_sheet_mock = action_sheet_class_mock_;
    OCMStub([action_sheet_mock start]).andDo(^(NSInvocation*) {
      ++action_sheet_start_count_;
    });
    OCMStub([action_sheet_mock stop]).andDo(^(NSInvocation*) {
      ++action_sheet_stop_count_;
    });
  }

  // Starts `coordinator_` and requests `action_type` on the displayed group
  // through the view controller's action handler.
  void StartAndRequestAction(TabGroupActionType action_type) {
    [coordinator_ start];
    const TabGroup* group =
        browser_->GetWebStateList()->GetGroupOfWebStateAt(0);
    ASSERT_TRUE(group);
    [coordinator_.viewController.tabGroupActionHandler
        requestTabGroupAction:action_type
                        group:group->GetWeakPtr()
                   sourceView:coordinator_.viewController.view];
  }

  // Needed for test profile created by TestBrowser().
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<tab_groups::FakeTabGroupSyncService> tab_group_sync_service_;
  std::unique_ptr<TestBrowser> browser_;
  id<TabGroupsCommands> tab_groups_commands_handler_;
  UIViewController* base_view_controller_;
  TabGridModeHolder* mode_holder_;
  TabGroupCoordinator* coordinator_;
  id action_sheet_class_mock_;
  ProceduralBlock destructive_action_ = nil;
  ProceduralBlock cancel_action_ = nil;
  int action_sheet_start_count_ = 0;
  int action_sheet_stop_count_ = 0;
};

// Same as TabGroupCoordinatorTest, but with the Join-only Shared Tab Groups
// feature enabled.
class TabGroupCoordinatorWithSharedTabGroupsJoinOnlyTest
    : public TabGroupCoordinatorTest {
 protected:
  TabGroupCoordinatorWithSharedTabGroupsJoinOnlyTest() {
    feature_list_.Reset();
    feature_list_.InitWithFeatures(
        {data_sharing::features::kDataSharingJoinOnly}, {});
  }
};

// Same as TabGroupCoordinatorTest, but with the Shared Tab Groups feature
// fully enabled.
class TabGroupCoordinatorWithSharedTabGroupsTest
    : public TabGroupCoordinatorTest {
 protected:
  TabGroupCoordinatorWithSharedTabGroupsTest() {
    feature_list_.Reset();
    feature_list_.InitWithFeatures(
        {data_sharing::features::kDataSharingFeature}, {});
  }
};

// Checks that the coordinator and its view controller are created upon start.
TEST_F(TabGroupCoordinatorTest, Started) {
  [coordinator_ start];

  EXPECT_NE(coordinator_, nil);
  EXPECT_NE(coordinator_.viewController, nil);
}

// Checks that the coordinator and its view controller are created upon start.
TEST_F(TabGroupCoordinatorWithSharedTabGroupsJoinOnlyTest, Started) {
  [coordinator_ start];

  EXPECT_NE(coordinator_, nil);
  EXPECT_NE(coordinator_.viewController, nil);
}

// Checks that the coordinator and its view controller are created upon start.
TEST_F(TabGroupCoordinatorWithSharedTabGroupsTest, Started) {
  [coordinator_ start];

  EXPECT_NE(coordinator_, nil);
  EXPECT_NE(coordinator_.viewController, nil);
}

// Tests that the coordinator handles the group actions of its view controller.
TEST_F(TabGroupCoordinatorTest, HandlesGroupActions) {
  [coordinator_ start];

  EXPECT_EQ(static_cast<id>(coordinator_),
            static_cast<id>(coordinator_.viewController.tabGroupActionHandler));
}

// Tests that requesting a group action presents a confirmation.
TEST_F(TabGroupCoordinatorTest, RequestActionPresentsConfirmation) {
  StubActionSheetCoordinator();

  StartAndRequestAction(TabGroupActionType::kUngroupTabGroup);

  EXPECT_EQ(1, action_sheet_start_count_);
  EXPECT_TRUE(destructive_action_);
  EXPECT_TRUE(cancel_action_);
}

// Tests that confirming the ungroup action ungroups the group and dismisses the
// tab group view exactly once, even though the coordinator is stopped while the
// action is executed.
TEST_F(TabGroupCoordinatorTest, ConfirmUngroupHidesTabGroup) {
  StubActionSheetCoordinator();
  StartAndRequestAction(TabGroupActionType::kUngroupTabGroup);
  ASSERT_TRUE(destructive_action_);
  // Mimics `BaseGridCoordinator`, which stops the coordinator synchronously.
  __block int hide_count = 0;
  __weak TabGroupCoordinator* weak_coordinator = coordinator_;
  OCMStub([tab_groups_commands_handler_ hideTabGroup]).andDo(^(NSInvocation*) {
    ++hide_count;
    [weak_coordinator stop];
  });

  destructive_action_();

  EXPECT_EQ(0u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
  EXPECT_EQ(1, hide_count);
}

// Tests that cancelling the confirmation keeps the group and the tab group
// view.
TEST_F(TabGroupCoordinatorTest, CancelConfirmationKeepsTabGroup) {
  StubActionSheetCoordinator();
  StartAndRequestAction(TabGroupActionType::kDeleteTabGroup);
  ASSERT_TRUE(cancel_action_);
  OCMReject([tab_groups_commands_handler_ hideTabGroup]);

  cancel_action_();

  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_OCMOCK_VERIFY((id)tab_groups_commands_handler_);
}

// Tests that stopping the coordinator dismisses a pending confirmation.
TEST_F(TabGroupCoordinatorTest, StopDismissesConfirmation) {
  StubActionSheetCoordinator();
  StartAndRequestAction(TabGroupActionType::kDeleteTabGroup);
  ASSERT_EQ(0, action_sheet_stop_count_);

  [coordinator_ stop];

  EXPECT_EQ(1, action_sheet_stop_count_);
  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
}

// Tests that stopping the child coordinators dismisses a pending confirmation.
TEST_F(TabGroupCoordinatorTest, StopChildCoordinatorsDismissesConfirmation) {
  StubActionSheetCoordinator();
  StartAndRequestAction(TabGroupActionType::kUngroupTabGroup);
  ASSERT_EQ(0, action_sheet_stop_count_);

  [coordinator_ stopChildCoordinators];

  EXPECT_EQ(1, action_sheet_stop_count_);
  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
}

}  // namespace
