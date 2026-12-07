// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/coordinator/tab_group_confirmation_coordinator.h"

#import <memory>
#import <optional>

#import "base/functional/bind.h"
#import "base/scoped_observation.h"
#import "base/uuid.h"
#import "components/collaboration/public/collaboration_controller_delegate.h"
#import "components/collaboration/public/collaboration_flow_entry_point.h"
#import "components/collaboration/public/service_status.h"
#import "components/collaboration/test_support/mock_collaboration_service.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#import "components/saved_tab_groups/test_support/saved_tab_group_test_utils.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_action_type.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using collaboration::CollaborationControllerDelegate;
using collaboration::MockCollaborationService;
using tab_groups::EitherGroupID;
using tab_groups::FakeTabGroupSyncService;
using tab_groups::TabGroupId;
using testing::_;

namespace {

// Builds a `FakeTabGroupSyncService` for testing.
std::unique_ptr<KeyedService> BuildFakeTabGroupSyncService(
    ProfileIOS& profile) {
  return std::make_unique<FakeTabGroupSyncService>();
}

// Builds a `NiceMock<MockCollaborationService>` configured with
// `kEnabledCreateAndJoin` for testing.
std::unique_ptr<KeyedService> BuildMockCollaborationService(
    ProfileIOS& profile) {
  collaboration::ServiceStatus status;
  status.collaboration_status =
      collaboration::CollaborationStatus::kEnabledCreateAndJoin;
  auto mock = std::make_unique<testing::NiceMock<MockCollaborationService>>();
  ON_CALL(*mock, GetServiceStatus()).WillByDefault(testing::Return(status));
  return mock;
}

// Stops `coordinator` on any `WebStateList` change.
class StopCoordinatorObserver : public WebStateListObserver {
 public:
  explicit StopCoordinatorObserver(TabGroupConfirmationCoordinator* coordinator)
      : coordinator_(coordinator) {}

  void WebStateListDidChange(WebStateList* web_state_list,
                             const WebStateListChange& change,
                             const WebStateListStatus& status) override {
    [coordinator_ stop];
  }

 private:
  __weak TabGroupConfirmationCoordinator* coordinator_;
};

}  // namespace

class TabGroupConfirmationCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindOnce(&BuildFakeTabGroupSyncService));
    builder.AddTestingFactory(
        collaboration::CollaborationServiceFactory::GetInstance(),
        base::BindOnce(&BuildMockCollaborationService));
    profile_ = std::move(builder).Build();

    browser_.emplace(profile_.get());
    other_browser_.emplace(profile_.get());
    browser_list_ = BrowserListFactory::GetForProfile(profile_.get());
    browser_list_->AddBrowser(&*browser_);
    browser_list_->AddBrowser(&*other_browser_);

    base_view_controller_ = [[UIViewController alloc] init];
    source_view_ = [[UIView alloc] init];

    sync_service_ = static_cast<FakeTabGroupSyncService*>(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
    collaboration_service_ = static_cast<MockCollaborationService*>(
        collaboration::CollaborationServiceFactory::GetForProfile(
            profile_.get()));

    StubActionSheetCoordinator();
  }

  void TearDown() override {
    [action_sheet_class_mock_ stopMocking];
    browser_list_->RemoveBrowser(&*other_browser_);
    browser_list_->RemoveBrowser(&*browser_);
    other_browser_.reset();
    browser_.reset();
    PlatformTest::TearDown();
  }

  // Stubs `ActionSheetCoordinator` to capture the destructive and cancel action
  // blocks without presenting UI.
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
      action_sheet_started_ = true;
    });
    OCMStub([action_sheet_mock stop]);
  }

  // Adds a tab and creates a 1-tab group in `browser`.
  const TabGroup* AddGroupToBrowser(Browser* browser,
                                    const std::u16string& title = u"Group") {
    WebStateList* web_state_list = browser->GetWebStateList();
    int index = web_state_list->InsertWebState(
        std::make_unique<web::FakeWebState>(),
        WebStateList::InsertionParams::Automatic().Activate());
    tab_groups::TabGroupVisualData visual_data(
        title, tab_groups::TabGroupColorId::kBlue);
    return web_state_list->CreateGroup({index}, visual_data,
                                       TabGroupId::GenerateNew());
  }

  // Creates a `TabGroupConfirmationCoordinator` wired to record its completion
  // result in `confirmed_result_`.
  TabGroupConfirmationCoordinator* CreateCoordinator(
      TabGroupActionType action_type,
      EitherGroupID group_id,
      Browser* browser = nullptr) {
    TabGroupConfirmationCoordinator* coordinator =
        [[TabGroupConfirmationCoordinator alloc]
            initWithBaseViewController:base_view_controller_
                               browser:browser ? browser : &*browser_
                            actionType:action_type
                               groupID:std::move(group_id)
                            sourceView:source_view_];
    coordinator.completion = ^(BOOL confirmed) {
      confirmed_result_ = static_cast<bool>(confirmed);
    };
    return coordinator;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  std::optional<TestBrowser> other_browser_;
  raw_ptr<BrowserList> browser_list_;
  raw_ptr<FakeTabGroupSyncService> sync_service_;
  raw_ptr<MockCollaborationService> collaboration_service_;
  UIViewController* base_view_controller_;
  UIView* source_view_;
  id action_sheet_class_mock_;
  ProceduralBlock destructive_action_ = nil;
  ProceduralBlock cancel_action_ = nil;
  bool action_sheet_started_ = false;
  std::optional<bool> confirmed_result_;
};

// Tests that confirming ungroup deletes the group while keeping its tabs.
TEST_F(TabGroupConfirmationCoordinatorTest, UngroupLocalTabGroup) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kUngroupTabGroup, group->tab_group_id());

  [coordinator start];
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, destructive_action_);

  destructive_action_();

  EXPECT_EQ(0u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_TRUE(*confirmed_result_);

  [coordinator stop];
}

// Tests that confirming delete on a local group closes its tabs and deletes
// the group.
TEST_F(TabGroupConfirmationCoordinatorTest, DeleteLocalTabGroup) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kDeleteTabGroup, group->tab_group_id());

  [coordinator start];
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, destructive_action_);

  destructive_action_();

  EXPECT_EQ(0u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(0, browser_->GetWebStateList()->count());
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_TRUE(*confirmed_result_);

  [coordinator stop];
}

// Tests that confirming delete reports `NO` when the group disappears while
// the confirmation sheet is open.
TEST_F(TabGroupConfirmationCoordinatorTest,
       DeleteLocalTabGroupIgnoredWhenGroupRemovedBeforeConfirm) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kDeleteTabGroup, group->tab_group_id());

  [coordinator start];
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, destructive_action_);

  // Remove the group before the user confirms.
  browser_->GetWebStateList()->DeleteGroup(group);

  destructive_action_();

  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_FALSE(*confirmed_result_);

  [coordinator stop];
}

// Tests that `completion` is still invoked with YES when a `WebStateList`
// observer synchronously stops the coordinator while the group is deleted.
TEST_F(TabGroupConfirmationCoordinatorTest,
       CompletionCalledWhenObserverStopsCoordinatorDuringDelete) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kDeleteTabGroup, group->tab_group_id());
  StopCoordinatorObserver observer(coordinator);
  base::ScopedObservation<WebStateList, WebStateListObserver> observation(
      &observer);
  observation.Observe(browser_->GetWebStateList());

  [coordinator start];
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, destructive_action_);

  destructive_action_();

  EXPECT_EQ(0, browser_->GetWebStateList()->count());
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_TRUE(*confirmed_result_);
}

// Tests that cancelling leaves the group untouched and invokes `completion`
// with NO.
TEST_F(TabGroupConfirmationCoordinatorTest, CancelDoesNotModifyGroup) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kDeleteTabGroup, group->tab_group_id());

  [coordinator start];
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, cancel_action_);

  cancel_action_();

  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_FALSE(*confirmed_result_);

  [coordinator stop];
}

// Tests that `dismissTabGroupConfirmation` cancels the flow and invokes
// `completion` with NO.
TEST_F(TabGroupConfirmationCoordinatorTest, DismissCommandCancelsFlow) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kUngroupTabGroup, group->tab_group_id());

  [coordinator start];
  ASSERT_TRUE(action_sheet_started_);

  [coordinator dismissTabGroupConfirmation];

  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_FALSE(*confirmed_result_);

  [coordinator stop];
}

// Tests that starting the coordinator for a missing group immediately invokes
// `completion` with NO without presenting an action sheet.
TEST_F(TabGroupConfirmationCoordinatorTest, MissingGroupCallsCompletionWithNO) {
  TabGroupConfirmationCoordinator* coordinator = CreateCoordinator(
      TabGroupActionType::kDeleteTabGroup, TabGroupId::GenerateNew());

  [coordinator start];

  EXPECT_FALSE(action_sheet_started_);
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_FALSE(*confirmed_result_);

  [coordinator stop];
}

// Tests that confirming a shared group leave flow runs the
// `CollaborationService` result callback with `kSuccess` and invokes
// `completion` with YES.
TEST_F(TabGroupConfirmationCoordinatorTest, LeaveSharedTabGroupConfirm) {
  const TabGroup* group = AddGroupToBrowser(&*browser_, u"Shared Group");
  TabGroupId group_id = group->tab_group_id();

  std::unique_ptr<CollaborationControllerDelegate> captured_delegate;
  EXPECT_CALL(*collaboration_service_,
              StartLeaveOrDeleteFlow(_, EitherGroupID(group_id), _))
      .WillOnce(
          [&](std::unique_ptr<CollaborationControllerDelegate> delegate,
              const EitherGroupID&,
              collaboration::CollaborationServiceLeaveOrDeleteEntryPoint) {
            captured_delegate = std::move(delegate);
          });

  TabGroupConfirmationCoordinator* coordinator =
      CreateCoordinator(TabGroupActionType::kLeaveSharedTabGroup, group_id);

  [coordinator start];
  ASSERT_NE(nullptr, captured_delegate);
  EXPECT_FALSE(action_sheet_started_);

  std::optional<CollaborationControllerDelegate::Outcome> outcome;
  captured_delegate->ShowLeaveDialog(
      group_id,
      base::BindOnce(
          [](std::optional<CollaborationControllerDelegate::Outcome>* out,
             CollaborationControllerDelegate::Outcome result) {
            *out = result;
          },
          &outcome));
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, destructive_action_);

  destructive_action_();

  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(CollaborationControllerDelegate::Outcome::kSuccess, *outcome);
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_TRUE(*confirmed_result_);

  [coordinator stop];
}

// Tests that cancelling a shared group leave flow runs the
// `CollaborationService` result callback with `kCancel` and invokes
// `completion` with NO.
TEST_F(TabGroupConfirmationCoordinatorTest, LeaveSharedTabGroupCancel) {
  const TabGroup* group = AddGroupToBrowser(&*browser_, u"Shared Group");
  TabGroupId group_id = group->tab_group_id();

  std::unique_ptr<CollaborationControllerDelegate> captured_delegate;
  EXPECT_CALL(*collaboration_service_,
              StartLeaveOrDeleteFlow(_, EitherGroupID(group_id), _))
      .WillOnce(
          [&](std::unique_ptr<CollaborationControllerDelegate> delegate,
              const EitherGroupID&,
              collaboration::CollaborationServiceLeaveOrDeleteEntryPoint) {
            captured_delegate = std::move(delegate);
          });

  TabGroupConfirmationCoordinator* coordinator =
      CreateCoordinator(TabGroupActionType::kLeaveSharedTabGroup, group_id);

  [coordinator start];
  ASSERT_NE(nullptr, captured_delegate);

  std::optional<CollaborationControllerDelegate::Outcome> outcome;
  captured_delegate->ShowLeaveDialog(
      group_id,
      base::BindOnce(
          [](std::optional<CollaborationControllerDelegate::Outcome>* out,
             CollaborationControllerDelegate::Outcome result) {
            *out = result;
          },
          &outcome));
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, cancel_action_);

  cancel_action_();

  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(CollaborationControllerDelegate::Outcome::kCancel, *outcome);
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_FALSE(*confirmed_result_);

  [coordinator stop];
}

// Tests that confirming a shared group delete flow by sync ID runs the
// `CollaborationService` result callback with `kSuccess`.
TEST_F(TabGroupConfirmationCoordinatorTest,
       DeleteSharedTabGroupBySyncIDConfirm) {
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  const base::Uuid sync_id = saved_group.saved_guid();
  sync_service_->AddGroup(saved_group);

  std::unique_ptr<CollaborationControllerDelegate> captured_delegate;
  EXPECT_CALL(*collaboration_service_,
              StartLeaveOrDeleteFlow(_, EitherGroupID(sync_id), _))
      .WillOnce(
          [&](std::unique_ptr<CollaborationControllerDelegate> delegate,
              const EitherGroupID&,
              collaboration::CollaborationServiceLeaveOrDeleteEntryPoint) {
            captured_delegate = std::move(delegate);
          });

  TabGroupConfirmationCoordinator* coordinator =
      CreateCoordinator(TabGroupActionType::kDeleteSharedTabGroup, sync_id);

  [coordinator start];
  ASSERT_NE(nullptr, captured_delegate);

  std::optional<CollaborationControllerDelegate::Outcome> outcome;
  captured_delegate->ShowDeleteDialog(
      sync_id,
      base::BindOnce(
          [](std::optional<CollaborationControllerDelegate::Outcome>* out,
             CollaborationControllerDelegate::Outcome result) {
            *out = result;
          },
          &outcome));
  ASSERT_TRUE(action_sheet_started_);
  ASSERT_NE(nil, destructive_action_);

  destructive_action_();

  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(CollaborationControllerDelegate::Outcome::kSuccess, *outcome);
  ASSERT_TRUE(confirmed_result_.has_value());
  EXPECT_TRUE(*confirmed_result_);

  [coordinator stop];
}

// Tests that stopping the coordinator directly cancels a pending shared flow
// with `kCancel` without invoking `completion`.
TEST_F(TabGroupConfirmationCoordinatorTest,
       StopCancelsSharedFlowWithoutCallingCompletion) {
  const TabGroup* group = AddGroupToBrowser(&*browser_, u"Shared Group");
  TabGroupId group_id = group->tab_group_id();

  std::unique_ptr<CollaborationControllerDelegate> captured_delegate;
  EXPECT_CALL(*collaboration_service_,
              StartLeaveOrDeleteFlow(_, EitherGroupID(group_id), _))
      .WillOnce(
          [&](std::unique_ptr<CollaborationControllerDelegate> delegate,
              const EitherGroupID&,
              collaboration::CollaborationServiceLeaveOrDeleteEntryPoint) {
            captured_delegate = std::move(delegate);
          });

  TabGroupConfirmationCoordinator* coordinator =
      CreateCoordinator(TabGroupActionType::kDeleteSharedTabGroup, group_id);

  [coordinator start];
  ASSERT_NE(nullptr, captured_delegate);

  std::optional<CollaborationControllerDelegate::Outcome> outcome;
  captured_delegate->ShowDeleteDialog(
      group_id,
      base::BindOnce(
          [](std::optional<CollaborationControllerDelegate::Outcome>* out,
             CollaborationControllerDelegate::Outcome result) {
            *out = result;
          },
          &outcome));
  ASSERT_TRUE(action_sheet_started_);

  [coordinator stop];

  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(CollaborationControllerDelegate::Outcome::kCancel, *outcome);
  EXPECT_FALSE(confirmed_result_.has_value());
}

// Tests that a late `CollaborationService` confirmation callback arriving after
// `-stop` cancels immediately without presenting an action sheet.
TEST_F(TabGroupConfirmationCoordinatorTest,
       StoppedCoordinatorIgnoresLateSharedConfirmationCallback) {
  const TabGroup* group = AddGroupToBrowser(&*browser_, u"Shared Group");
  TabGroupId group_id = group->tab_group_id();

  std::unique_ptr<CollaborationControllerDelegate> captured_delegate;
  EXPECT_CALL(*collaboration_service_,
              StartLeaveOrDeleteFlow(_, EitherGroupID(group_id), _))
      .WillOnce(
          [&](std::unique_ptr<CollaborationControllerDelegate> delegate,
              const EitherGroupID&,
              collaboration::CollaborationServiceLeaveOrDeleteEntryPoint) {
            captured_delegate = std::move(delegate);
          });

  TabGroupConfirmationCoordinator* coordinator =
      CreateCoordinator(TabGroupActionType::kLeaveSharedTabGroup, group_id);

  [coordinator start];
  ASSERT_NE(nullptr, captured_delegate);

  [coordinator stop];

  std::optional<CollaborationControllerDelegate::Outcome> outcome;
  captured_delegate->ShowLeaveDialog(
      group_id,
      base::BindOnce(
          [](std::optional<CollaborationControllerDelegate::Outcome>* out,
             CollaborationControllerDelegate::Outcome result) {
            *out = result;
          },
          &outcome));

  EXPECT_FALSE(action_sheet_started_);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(CollaborationControllerDelegate::Outcome::kCancel, *outcome);
  EXPECT_FALSE(confirmed_result_.has_value());
}
