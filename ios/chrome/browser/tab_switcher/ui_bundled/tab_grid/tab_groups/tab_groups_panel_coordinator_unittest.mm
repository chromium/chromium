// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_coordinator.h"

#import "components/collaboration/test_support/mock_collaboration_service.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/testing_pref_service.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/saved_tab_groups/test_support/saved_tab_group_test_utils.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/data_sharing/model/data_sharing_service_factory.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/saved_tab_groups/coordinator/tab_group_confirmation_coordinator.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_action_type.h"
#import "ios/chrome/browser/share_kit/model/share_kit_service_factory.h"
#import "ios/chrome/browser/share_kit/model/test_share_kit_service.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/disabled_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_container_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_toolbars_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_action_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_mediator_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_main_tab_grid_delegate.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@class TabGridToolbarsConfiguration;

namespace {

// Creates a test ShareKitService.
std::unique_ptr<KeyedService> BuildTestShareKitService(ProfileIOS& profile) {
  data_sharing::DataSharingService* data_sharing_service =
      data_sharing::DataSharingServiceFactory::GetForProfile(profile);
  TabGroupService* tab_group_service =
      TabGroupServiceFactory::GetForProfile(profile);

  return std::make_unique<TestShareKitService>(data_sharing_service, nullptr,
                                               nullptr, tab_group_service);
}

}  // namespace

@interface TestDisabledGridViewControllerDelegate
    : NSObject <DisabledGridViewControllerDelegate>
@end

@implementation TestDisabledGridViewControllerDelegate

#pragma mark - DisabledGridViewControllerDelegate

- (void)didTapLinkWithURL:(const GURL&)URL {
  // No-op.
}

- (bool)isViewControllerSubjectToParentalControls {
  return false;
}

@end

@interface TestToolbarsMutator : NSObject <GridToolbarsMutator>
@end

@implementation TestToolbarsMutator

#pragma mark - GridToolbarsMutator

- (void)setToolbarConfiguration:(TabGridToolbarsConfiguration*)configuration {
  // No-op.
}

- (void)setToolbarsButtonsDelegate:(id<TabGridToolbarsGridDelegate>)delegate {
  // No-op.
}

- (void)setButtonsEnabled:(BOOL)enabled {
  // No-op.
}

- (void)setIncognitoToolbarsBackgroundHidden:(BOOL)hidden {
  // No-op.
}

@end

class TabGroupsPanelCoordinatorTest : public PlatformTest {
 protected:
  TabGroupsPanelCoordinatorTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                ::testing::NiceMock<tab_groups::MockTabGroupSyncService>>));
    builder.AddTestingFactory(ShareKitServiceFactory::GetInstance(),
                              base::BindOnce(&BuildTestShareKitService));
    builder.AddTestingFactory(
        collaboration::CollaborationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                ::testing::NiceMock<collaboration::MockCollaborationService>>));
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    tab_grid_handler_mock_ = OCMProtocolMock(@protocol(TabGridCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:tab_grid_handler_mock_
                     forProtocol:@protocol(TabGridCommands)];

    application_handler_mock_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:application_handler_mock_
                     forProtocol:@protocol(SceneCommands)];

    tab_groups_handler_mock_ = OCMProtocolMock(@protocol(TabGroupsCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:tab_groups_handler_mock_
                     forProtocol:@protocol(TabGroupsCommands)];

    base_view_controller_ = [[UIViewController alloc] init];
    toolbars_mutator_ = [[TestToolbarsMutator alloc] init];
    disabled_grid_view_controller_delegate_ =
        [[TestDisabledGridViewControllerDelegate alloc] init];
    coordinator_ = [[TabGroupsPanelCoordinator alloc]
            initWithBaseViewController:base_view_controller_
                        regularBrowser:browser_.get()
                       toolbarsMutator:toolbars_mutator_
        disabledViewControllerDelegate:disabled_grid_view_controller_delegate_];
  }

  void TearDown() override {
    [coordinator_ stop];
    PlatformTest::TearDown();
  }

  // Needed for test profile created by TestBrowser().
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_;
  TestToolbarsMutator* toolbars_mutator_;
  TabGroupsPanelCoordinator* coordinator_;
  TestDisabledGridViewControllerDelegate*
      disabled_grid_view_controller_delegate_;
  id tab_grid_handler_mock_;
  id application_handler_mock_;
  id tab_groups_handler_mock_;
};

// Tests that the mediator and view controllers are nil before `start`.
TEST_F(TabGroupsPanelCoordinatorTest, NilPropertiesBeforeStart) {
  EXPECT_EQ(nil, coordinator_.mediator);
  EXPECT_EQ(nil, coordinator_.gridViewController);
  EXPECT_EQ(nil, coordinator_.disabledViewController);
  EXPECT_EQ(nil, coordinator_.gridContainerViewController);
}

// Tests that with no Incognito mode policy, the tab groups page is shown.
TEST_F(TabGroupsPanelCoordinatorTest, NoIncognitoPolicy_TabGroupsShown) {
  [coordinator_ start];

  EXPECT_NE(nil, coordinator_.mediator);
  EXPECT_EQ(toolbars_mutator_, coordinator_.mediator.toolbarsMutator);
  EXPECT_NE(nil, coordinator_.gridViewController);
  EXPECT_EQ(nil, coordinator_.disabledViewController);
  EXPECT_NE(nil, coordinator_.gridContainerViewController);
  EXPECT_EQ(coordinator_.gridViewController,
            coordinator_.gridContainerViewController.containedViewController);
}

// Tests that with Incognito mode disabled by policy, the tab groups page is
// shown.
TEST_F(TabGroupsPanelCoordinatorTest, IncognitoDisabled_TabGroupsShown) {
  // Disable Incognito with policy.
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kDisabled)));

  [coordinator_ start];

  EXPECT_NE(nil, coordinator_.mediator);
  EXPECT_EQ(toolbars_mutator_, coordinator_.mediator.toolbarsMutator);
  EXPECT_NE(nil, coordinator_.gridViewController);
  EXPECT_EQ(nil, coordinator_.disabledViewController);
  EXPECT_NE(nil, coordinator_.gridContainerViewController);
  EXPECT_EQ(coordinator_.gridViewController,
            coordinator_.gridContainerViewController.containedViewController);
}

// Tests that with Incognito mode forced by policy, the tab groups page is not
// shown. Instead, it's the disabled tab groups view.
TEST_F(TabGroupsPanelCoordinatorTest, IncognitoForced_TabGroupsDisabled) {
  // Force Incognito with policy.
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kForced)));

  [coordinator_ start];

  EXPECT_NE(nil, coordinator_.mediator);
  EXPECT_EQ(toolbars_mutator_, coordinator_.mediator.toolbarsMutator);
  EXPECT_EQ(nil, coordinator_.gridViewController);
  EXPECT_NE(nil, coordinator_.disabledViewController);
  EXPECT_EQ(disabled_grid_view_controller_delegate_,
            coordinator_.disabledViewController.delegate);
  EXPECT_NE(nil, coordinator_.gridContainerViewController);
  EXPECT_EQ(coordinator_.disabledViewController,
            coordinator_.gridContainerViewController.containedViewController);
}

// Tests that FacePileCoordinator instances are cached and reused for the same
// group, and that distinct coordinators are returned for different groups.
TEST_F(TabGroupsPanelCoordinatorTest, FacePileCoordinatorCaching) {
  [coordinator_ start];

  id<TabGroupsPanelMediatorDelegate> delegate =
      (id<TabGroupsPanelMediatorDelegate>)coordinator_;

  std::string group_id = "test-group-id";
  id<FacePileProviding> provider1 =
      [delegate facePileProviderForGroupID:group_id];
  id<FacePileProviding> provider2 =
      [delegate facePileProviderForGroupID:group_id];

  EXPECT_NE(nil, provider1);
  EXPECT_EQ(provider1, provider2);

  std::string group_id_2 = "test-group-id-2";
  id<FacePileProviding> provider3 =
      [delegate facePileProviderForGroupID:group_id_2];
  EXPECT_NE(provider1, provider3);
}

// Tests that requesting to leave or delete a shared group looks the group up,
// and neither starts the leave or delete flow nor presents anything if it no
// longer exists.
TEST_F(TabGroupsPanelCoordinatorTest,
       SharedGroupActionDoesNothingForMissingGroup) {
  [coordinator_ start];

  tab_groups::MockTabGroupSyncService* tab_group_sync_service =
      static_cast<tab_groups::MockTabGroupSyncService*>(
          tab_groups::TabGroupSyncServiceFactory::GetForProfile(
              profile_.get()));
  collaboration::MockCollaborationService* collaboration_service =
      static_cast<collaboration::MockCollaborationService*>(
          collaboration::CollaborationServiceFactory::GetForProfile(
              profile_.get()));
  const base::Uuid sync_id = base::Uuid::GenerateRandomV4();
  EXPECT_CALL(*tab_group_sync_service,
              GetGroup(::testing::Matcher<const base::Uuid&>(sync_id)))
      .Times(2)
      .WillRepeatedly(::testing::Return(std::nullopt));
  EXPECT_CALL(*collaboration_service,
              StartLeaveOrDeleteFlow(::testing::_, ::testing::_, ::testing::_))
      .Times(0);

  id<TabGroupsPanelActionCommands> handler =
      (id<TabGroupsPanelActionCommands>)coordinator_;
  UIView* source_view = [[UIView alloc] init];
  TabGroupsPanelItem* item = [[TabGroupsPanelItem alloc]
      initWithSavedTabGroupID:sync_id
                 sharingState:tab_groups::SharingState::kShared];
  [handler requestTabGroupAction:TabGroupActionType::kLeaveSharedTabGroup
                            item:item
                      sourceView:source_view];

  item = [[TabGroupsPanelItem alloc]
      initWithSavedTabGroupID:sync_id
                 sharingState:tab_groups::SharingState::kSharedAndOwned];
  [handler requestTabGroupAction:TabGroupActionType::kDeleteSharedTabGroup
                            item:item
                      sourceView:source_view];

  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
}

// Tests that requesting a delete action presents the confirmation sheet and
// deletes the requested group when confirmed.
TEST_F(TabGroupsPanelCoordinatorTest, RequestDeleteStartsConfirmation) {
  [coordinator_ start];

  id action_sheet_class_mock = OCMClassMock([ActionSheetCoordinator class]);
  ActionSheetCoordinator* action_sheet_mock = action_sheet_class_mock;
  OCMStub([action_sheet_class_mock alloc]).andReturn(action_sheet_class_mock);
  OCMStub([[action_sheet_class_mock ignoringNonObjectArgs]
              initWithBaseViewController:[OCMArg any]
                                 browser:nullptr
                                   title:[OCMArg any]
                                 message:[OCMArg any]
                                    rect:CGRectZero
                                    view:[OCMArg any]])
      .andReturn(action_sheet_class_mock);
  OCMStub([action_sheet_class_mock alertController])
      .andReturn([UIAlertController
          alertControllerWithTitle:nil
                           message:nil
                    preferredStyle:UIAlertControllerStyleActionSheet]);
  __block ProceduralBlock destructive_action = nil;
  OCMStub([action_sheet_class_mock
              addItemWithTitle:[OCMArg any]
                        action:[OCMArg any]
                         style:UIAlertActionStyleDestructive])
      .andDo(^(NSInvocation* invocation) {
        void* raw_block = nullptr;
        [invocation getArgument:&raw_block atIndex:3];
        destructive_action = [(__bridge ProceduralBlock)raw_block copy];
      });
  OCMStub([action_sheet_class_mock addItemWithTitle:[OCMArg any]
                                             action:[OCMArg any]
                                              style:UIAlertActionStyleCancel]);
  OCMExpect([action_sheet_mock start]);
  OCMStub([action_sheet_mock stop]);

  tab_groups::SavedTabGroup group = tab_groups::test::CreateTestSavedTabGroup();
  const base::Uuid sync_id = group.saved_guid();
  tab_groups::MockTabGroupSyncService* tab_group_sync_service =
      static_cast<tab_groups::MockTabGroupSyncService*>(
          tab_groups::TabGroupSyncServiceFactory::GetForProfile(
              profile_.get()));
  EXPECT_CALL(*tab_group_sync_service,
              GetGroup(::testing::Matcher<const base::Uuid&>(sync_id)))
      .WillRepeatedly(::testing::Return(group));

  TabGroupsPanelItem* item = [[TabGroupsPanelItem alloc]
      initWithSavedTabGroupID:sync_id
                 sharingState:tab_groups::SharingState::kNotShared];
  [(id<TabGroupsPanelActionCommands>)coordinator_
      requestTabGroupAction:TabGroupActionType::kDeleteTabGroup
                       item:item
                 sourceView:[[UIView alloc] init]];
  item = nil;
  EXPECT_OCMOCK_VERIFY(action_sheet_class_mock);
  ASSERT_NE(nil, destructive_action);

  EXPECT_CALL(*tab_group_sync_service,
              RemoveGroup(::testing::Matcher<const base::Uuid&>(sync_id)));
  destructive_action();

  [action_sheet_class_mock stopMocking];
}
