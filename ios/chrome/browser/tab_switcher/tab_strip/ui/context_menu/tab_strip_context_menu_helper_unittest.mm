// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/tab_strip/ui/context_menu/tab_strip_context_menu_helper.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "components/collaboration/test_support/mock_collaboration_service.h"
#import "components/data_sharing/public/group_data.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/sync/base/collaboration_id.h"
#import "components/tab_groups/tab_group_color.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/web_state_list_builder_from_description.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/context_menu/tab_strip_group_action_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_action_type.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_item.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Returns the action titled `title` in `elements` or in their submenus, or nil.
UIAction* FindActionWithTitle(NSArray<UIMenuElement*>* elements,
                              NSString* title) {
  for (UIMenuElement* element in elements) {
    if (UIAction* action = base::apple::ObjCCast<UIAction>(element)) {
      if ([action.title isEqualToString:title]) {
        return action;
      }
    } else if (UIMenu* menu = base::apple::ObjCCast<UIMenu>(element)) {
      if (UIAction* submenu_action =
              FindActionWithTitle(menu.children, title)) {
        return submenu_action;
      }
    }
  }
  return nil;
}

}  // namespace

// Tests for `TabStripContextMenuHelper`.
class TabStripContextMenuHelperTest : public PlatformTest {
 protected:
  ~TabStripContextMenuHelperTest() override { [helper_ disconnect]; }

  // Creates the profile, a browser with a group and the helper. If `role` is
  // set, the group is shared and the user has `role` in it.
  void SetUpWithSharedGroupRole(std::optional<data_sharing::MemberRole> role) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindOnce(
            [](bool shared) -> std::unique_ptr<KeyedService> {
              auto service = std::make_unique<
                  testing::NiceMock<tab_groups::MockTabGroupSyncService>>();
              if (!shared) {
                return service;
              }
              tab_groups::SavedTabGroup saved_group(
                  u"Group", tab_groups::TabGroupColorId::kGrey, /*urls=*/{},
                  /*position=*/std::nullopt);
              saved_group.SetCollaborationId(
                  syncer::CollaborationId("collaboration"));
              ON_CALL(*service,
                      GetGroup(testing::An<const tab_groups::EitherGroupID&>()))
                  .WillByDefault(testing::Return(saved_group));
              ON_CALL(
                  *service,
                  GetGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
                  .WillByDefault(testing::Return(saved_group));
              return service;
            },
            role.has_value()));
    builder.AddTestingFactory(
        collaboration::CollaborationServiceFactory::GetInstance(),
        base::BindOnce(
            [](data_sharing::MemberRole member_role)
                -> std::unique_ptr<KeyedService> {
              auto service = std::make_unique<
                  testing::NiceMock<collaboration::MockCollaborationService>>();
              ON_CALL(*service, GetCurrentUserRoleForGroup(testing::_))
                  .WillByDefault(testing::Return(member_role));
              return service;
            },
            role.value_or(data_sharing::MemberRole::kUnknown)));
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    WebStateList* web_state_list = browser_->GetWebStateList();
    WebStateListBuilderFromDescription list_builder(web_state_list);
    ASSERT_TRUE(list_builder.BuildWebStateListFromDescription("| a* [ 0 b c ]",
                                                              profile_.get()));
    group_item_ = [[TabGroupItem alloc]
        initWithTabGroup:list_builder.GetTabGroupForIdentifier('0')];

    helper_ = [[TabStripContextMenuHelper alloc]
        initWithBrowserList:BrowserListFactory::GetForProfile(profile_.get())
               webStateList:web_state_list];
    helper_.profile = profile_.get();
    group_action_handler_ =
        OCMStrictProtocolMock(@protocol(TabStripGroupActionCommands));
    helper_.tabStripGroupActionHandler = group_action_handler_;
  }

  // Returns the action with the title of `message_id` in the context menu of
  // the group.
  UIAction* GroupMenuAction(int message_id) {
    UIContextMenuConfiguration* configuration = [helper_
        contextMenuConfigurationForTabGroupItem:group_item_
                                     originView:source_view_
                                   menuScenario:
                                       kMenuScenarioHistogramTabStripEntry];
    UIContextMenuActionProvider action_provider =
        [configuration valueForKey:@"actionProvider"];
    UIMenu* menu = action_provider(@[]);
    return FindActionWithTitle(menu.children,
                               l10n_util::GetNSString(message_id));
  }

  // Checks that triggering the action titled `message_id` requests
  // `action_type` on the group.
  void ExpectActionRequestsGroupAction(int message_id,
                                       TabGroupActionType action_type) {
    UIAction* action = GroupMenuAction(message_id);
    ASSERT_TRUE(action);
    OCMExpect([group_action_handler_ requestTabGroupAction:action_type
                                                 groupItem:group_item_
                                                sourceView:source_view_]);
    [action performWithSender:nil target:nil];
    EXPECT_OCMOCK_VERIFY(group_action_handler_);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  TabGroupItem* group_item_;
  UIView* source_view_ = [[UIView alloc] init];
  id group_action_handler_;
  TabStripContextMenuHelper* helper_;
};

// Tests that the ungroup action of a non-shared group requests the ungroup
// group action.
TEST_F(TabStripContextMenuHelperTest, UngroupRequestsGroupAction) {
  SetUpWithSharedGroupRole(std::nullopt);
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_UNGROUP,
                                  TabGroupActionType::kUngroupTabGroup);
}

// Tests that the delete action of a non-shared group requests the delete group
// action.
TEST_F(TabStripContextMenuHelperTest, DeleteRequestsGroupAction) {
  SetUpWithSharedGroupRole(std::nullopt);
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_DELETEGROUP,
                                  TabGroupActionType::kDeleteTabGroup);
}

// Tests that the leave action of a shared group, for a member, requests the
// leave shared group action.
TEST_F(TabStripContextMenuHelperTest, LeaveSharedRequestsGroupAction) {
  SetUpWithSharedGroupRole(data_sharing::MemberRole::kMember);
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP));
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP,
                                  TabGroupActionType::kLeaveSharedTabGroup);
}

// Tests that the delete action of a shared group, for its owner, requests the
// delete shared group action.
TEST_F(TabStripContextMenuHelperTest, DeleteSharedRequestsGroupAction) {
  SetUpWithSharedGroupRole(data_sharing::MemberRole::kOwner);
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP));
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP,
                                  TabGroupActionType::kDeleteSharedTabGroup);
}
