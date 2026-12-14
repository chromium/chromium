// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_context_menu/tab_context_menu_helper.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/collaboration/test_support/mock_collaboration_service.h"
#import "components/data_sharing/public/group_data.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/send_tab_to_self/entry_point_display_reason.h"
#import "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#import "components/sync/base/collaboration_id.h"
#import "components/tab_groups/tab_group_color.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/menu/ui_bundled/tab_context_menu_delegate.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_removal_type.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/web_state_list_builder_from_description.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/sync/model/send_tab_to_self_sync_service_factory.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_item_identifier.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_context_menu/tab_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_context_menu/tab_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_removal_commands.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

@interface TabContextMenuHelper (Testing)
- (BOOL)canCloseOtherTabsForTabWithID:(web::WebStateID)tabID;
- (BOOL)canSendToYourDeviceForItem:(TabItem*)item;
@end

// Fake `TabContextMenuDelegate` recording share invocations.
@interface FakeTabContextMenuShareDelegate : NSObject <TabContextMenuDelegate>

// Number of `-shareURL:...` invocations.
@property(nonatomic, readonly) int shareCallCount;

// URL passed to the last `-shareURL:...` invocation.
@property(nonatomic, readonly) GURL lastSharedURL;

// `incognito` flag passed to the last `-shareURL:...` invocation.
@property(nonatomic, readonly, getter=isLastIncognito) BOOL lastIncognito;

@end

@implementation FakeTabContextMenuShareDelegate

#pragma mark - TabContextMenuDelegate

- (void)shareURL:(const GURL&)URL
           title:(NSString*)title
        scenario:(SharingScenario)scenario
        fromView:(UIView*)view
       incognito:(BOOL)incognito {
  _shareCallCount++;
  _lastSharedURL = URL;
  _lastIncognito = incognito;
}

- (void)removeSessionAtTableSectionWithIdentifier:(NSInteger)sectionIdentifier {
  // No-op.
}

- (synced_sessions::DistantSession const*)sessionForTableSectionWithIdentifier:
    (NSInteger)sectionIdentifier {
  return nullptr;
}

@end

// Fake `TabGroupRemovalCommands` handler recording the tab group removal
// requests.
@interface FakeContextMenuTabGroupRemovalHandler
    : NSObject <TabGroupRemovalCommands>

// Number of times a tab group removal has been requested.
@property(nonatomic, readonly) int removalRequestCount;

// Action type of the last request, if any.
@property(nonatomic, readonly) std::optional<TabGroupRemovalType>
    lastRemovalType;

// Source view of the last request.
@property(nonatomic, readonly) UIView* lastSourceView;

// Group passed to the last request, or nullptr if it is no longer valid.
@property(nonatomic, readonly) const TabGroup* lastGroup;

@end

@implementation FakeContextMenuTabGroupRemovalHandler {
  base::WeakPtr<const TabGroup> _lastGroup;
}

- (const TabGroup*)lastGroup {
  return _lastGroup.get();
}

#pragma mark - TabGroupRemovalCommands

- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                         group:(base::WeakPtr<const TabGroup>)group
                    sourceView:(UIView*)sourceView {
  _removalRequestCount++;
  _lastRemovalType = removalType;
  _lastGroup = group;
  _lastSourceView = sourceView;
}

@end

namespace {

const char kTestShareURL[] = "https://example.com/share";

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

// Test fixture for TabContextMenuHelper.
class TabContextMenuHelperTest : public PlatformTest {
 public:
  TabContextMenuHelperTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        SendTabToSelfSyncServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<send_tab_to_self::StubSendTabToSelfSyncService>));
    profile_ = std::move(builder).Build();

    browser_ = std::make_unique<TestBrowser>(profile_.get());

    // Add browser to BrowserList
    BrowserList* list = BrowserListFactory::GetForProfile(profile_.get());
    list->AddBrowser(browser_.get());

    helper_ = [[TabContextMenuHelper alloc] initWithProfile:profile_.get()
                                     tabContextMenuDelegate:nil];
  }

  void SetUp() override { PlatformTest::SetUp(); }

  // Triggers the share menu action for a tab in `browser` and verifies the
  // `incognito` flag forwarded to the delegate.
  void ExpectShareMenuForwardsIncognito(Browser* browser,
                                        bool expected_incognito) {
    ProfileIOS* profile = browser->GetProfile();
    WebStateListBuilderFromDescription list_builder(browser->GetWebStateList());
    ASSERT_TRUE(list_builder.BuildWebStateListFromDescription("| a*", profile));
    web::WebState* web_state = list_builder.GetWebStateForIdentifier('a');
    static_cast<web::FakeWebState*>(web_state)->SetCurrentURL(
        GURL(kTestShareURL));

    FakeTabContextMenuShareDelegate* share_delegate =
        [[FakeTabContextMenuShareDelegate alloc] init];
    TabContextMenuHelper* helper =
        [[TabContextMenuHelper alloc] initWithProfile:profile
                               tabContextMenuDelegate:share_delegate];

    TabCell* cell = [[TabCell alloc] init];
    cell.itemIdentifier = [GridItemIdentifier tabIdentifier:web_state];
    UIContextMenuConfiguration* configuration = [helper
        contextMenuConfigurationForTabCell:cell
                              menuScenario:kMenuScenarioHistogramTabGridEntry];
    UIContextMenuActionProvider action_provider =
        [configuration valueForKey:@"actionProvider"];
    UIMenu* menu = action_provider(@[]);
    UIAction* share_action = FindActionWithTitle(
        menu.children, l10n_util::GetNSString(IDS_IOS_SHARE_BUTTON_LABEL));
    ASSERT_TRUE(share_action);
    [share_action performWithSender:nil target:nil];

    EXPECT_EQ(1, share_delegate.shareCallCount);
    EXPECT_EQ(GURL(kTestShareURL), share_delegate.lastSharedURL);
    EXPECT_EQ(expected_incognito,
              static_cast<bool>(share_delegate.lastIncognito));
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  TabContextMenuHelper* helper_;
};

// Tests "Close Other Tabs" with only regular tabs.
TEST_F(TabContextMenuHelperTest, CanCloseOtherTabs_RegularTabs) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a*"));
  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();
  // Only 1 regular tab, should be disabled.
  EXPECT_FALSE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);

  // Clear logic not needed as we split tests, but if we wanted to reuse:
  // browser_->GetWebStateList()->CloseAllWebStates(...);
}

TEST_F(TabContextMenuHelperTest, CanCloseOtherTabs_MultipleRegularTabs) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c"));
  EXPECT_EQ(3, browser_->GetWebStateList()->count());

  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();
  web::WebStateID identifier_b =
      builder.GetWebStateForIdentifier('b')->GetUniqueIdentifier();

  // Multiple regular tabs.
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_b]);
}

TEST_F(TabContextMenuHelperTest, CanCloseOtherTabs_PinnedTabOnly) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("a |"));
  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();
  // 1 pinned tab, 0 regular tabs.
  EXPECT_FALSE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);
}

TEST_F(TabContextMenuHelperTest, CanCloseOtherTabs_PinnedAndRegularTabs) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("a | b*"));
  EXPECT_EQ(2, browser_->GetWebStateList()->count());
  EXPECT_EQ(1, browser_->GetWebStateList()->pinned_tabs_count());

  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();
  web::WebStateID identifier_b =
      builder.GetWebStateForIdentifier('b')->GetUniqueIdentifier();

  // 'a' is pinned. Should be able to close 'b' (regular).
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);
  // 'b' is regular. Should NOT be able to close others (no other regular tabs).
  EXPECT_FALSE([helper_ canCloseOtherTabsForTabWithID:identifier_b]);
}

TEST_F(TabContextMenuHelperTest,
       CanCloseOtherTabs_PinnedAndMultipleRegularTabs) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("a | b* c"));
  EXPECT_EQ(3, browser_->GetWebStateList()->count());

  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();
  web::WebStateID identifier_b =
      builder.GetWebStateForIdentifier('b')->GetUniqueIdentifier();
  web::WebStateID identifier_c =
      builder.GetWebStateForIdentifier('c')->GetUniqueIdentifier();

  // 'a' is pinned. Should be able to close 'b' and 'c'.
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);
  // 'b' is regular. Should be able to close 'c'.
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_b]);
  // 'c' is regular. Should be able to close 'b'.
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_c]);
}

// Tests "Close Other Tabs" for a single tab in a group.
TEST_F(TabContextMenuHelperTest, CanCloseOtherTabs_SingleTabInGroup) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  // Create a group with identifier '0' containing regular tab 'a'.
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| [ 0 a* ]"));
  EXPECT_EQ(1, browser_->GetWebStateList()->count());

  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();

  // Only 1 tab in the group, should be disabled.
  EXPECT_FALSE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);
}

// Tests "Close Other Tabs" for multiple tabs in a group.
TEST_F(TabContextMenuHelperTest, CanCloseOtherTabs_MultipleTabsInGroup) {
  WebStateListBuilderFromDescription builder(browser_->GetWebStateList());
  // Create a group with identifier '0' containing regular tabs 'a' and 'b'.
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| [ 0 a* b ]"));
  EXPECT_EQ(2, browser_->GetWebStateList()->count());

  web::WebStateID identifier_a =
      builder.GetWebStateForIdentifier('a')->GetUniqueIdentifier();
  web::WebStateID identifier_b =
      builder.GetWebStateForIdentifier('b')->GetUniqueIdentifier();

  // Multiple tabs in the group, should be enabled.
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_a]);
  EXPECT_TRUE([helper_ canCloseOtherTabsForTabWithID:identifier_b]);
}

// Tests that `canSendToYourDeviceForItem:` returns YES if the sync service
// offers it.
TEST_F(TabContextMenuHelperTest, CanSendToYourDevice_FeatureEnabled) {
  send_tab_to_self::StubSendTabToSelfSyncService* service =
      static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
          SendTabToSelfSyncServiceFactory::GetForProfile(profile_.get()));
  service->SetEntryPointDisplayReason(
      send_tab_to_self::EntryPointDisplayReason::kOfferFeature);

  TabItem* item = [[TabItem alloc] initWithTitle:@"Google"
                                             URL:GURL("https://google.com")];
  EXPECT_TRUE([helper_ canSendToYourDeviceForItem:item]);
}

// Tests that `canSendToYourDeviceForItem:` returns NO if the sync service does
// not offer it.
TEST_F(TabContextMenuHelperTest, CanSendToYourDevice_NoDisplayReason) {
  send_tab_to_self::StubSendTabToSelfSyncService* service =
      static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
          SendTabToSelfSyncServiceFactory::GetForProfile(profile_.get()));
  service->SetEntryPointDisplayReason(std::nullopt);

  TabItem* item = [[TabItem alloc] initWithTitle:@"Google"
                                             URL:GURL("https://google.com")];
  EXPECT_FALSE([helper_ canSendToYourDeviceForItem:item]);
}

// Tests that `canSendToYourDeviceForItem:` returns NO if the profile is
// incognito.
TEST_F(TabContextMenuHelperTest, CanSendToYourDevice_Incognito) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  TabContextMenuHelper* otr_helper =
      [[TabContextMenuHelper alloc] initWithProfile:otr_profile
                             tabContextMenuDelegate:nil];

  TabItem* item = [[TabItem alloc] initWithTitle:@"Google"
                                             URL:GURL("https://google.com")];
  EXPECT_FALSE([otr_helper canSendToYourDeviceForItem:item]);
}

// Tests that sharing a regular tab forwards `incognito:NO` to the delegate.
TEST_F(TabContextMenuHelperTest, ShareActionForwardsRegularState) {
  ExpectShareMenuForwardsIncognito(browser_.get(),
                                   /*expected_incognito=*/false);
}

// Tests that sharing an incognito tab forwards `incognito:YES` to the delegate.
TEST_F(TabContextMenuHelperTest, ShareActionForwardsIncognitoState) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  TestBrowser otr_browser(otr_profile);
  BrowserList* list = BrowserListFactory::GetForProfile(otr_profile);
  list->AddBrowser(&otr_browser);
  ExpectShareMenuForwardsIncognito(&otr_browser,
                                   /*expected_incognito=*/true);
}

// Test fixture for the context menu of the group cells of
// `TabContextMenuHelper`.
class TabContextMenuHelperGroupCellTest : public PlatformTest {
 protected:
  // Creates the profile, a browser with a group, its cell and the helper. If
  // `role` is set, the group is shared and the user has `role` in it. If
  // `incognito` is true, the group and the helper use the off-the-record
  // profile.
  void SetUpWithSharedGroupRole(std::optional<data_sharing::MemberRole> role,
                                bool incognito = false) {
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
    ProfileIOS* profile =
        incognito ? profile_->GetOffTheRecordProfile() : profile_.get();
    browser_ = std::make_unique<TestBrowser>(profile);

    WebStateListBuilderFromDescription list_builder(
        browser_->GetWebStateList());
    ASSERT_TRUE(list_builder.BuildWebStateListFromDescription("| a* [ 0 b c ]",
                                                              profile));
    group_ = list_builder.GetTabGroupForIdentifier('0');
    cell_ = [[TabCell alloc] init];
    cell_.itemIdentifier = [GridItemIdentifier groupIdentifier:group_];

    helper_ = [[TabContextMenuHelper alloc] initWithProfile:profile
                                     tabContextMenuDelegate:nil];
    group_removal_handler_ =
        [[FakeContextMenuTabGroupRemovalHandler alloc] init];
    helper_.tabGroupRemovalHandler = group_removal_handler_;
  }

  // Returns the action with the title of `message_id` in the context menu of
  // the group cell.
  UIAction* GroupMenuAction(int message_id) {
    UIContextMenuConfiguration* configuration = [helper_
        contextMenuConfigurationForTabGroupCell:cell_
                                   menuScenario:
                                       kMenuScenarioHistogramTabGridEntry];
    UIContextMenuActionProvider action_provider =
        [configuration valueForKey:@"actionProvider"];
    UIMenu* menu = action_provider(@[]);
    return FindActionWithTitle(menu.children,
                               l10n_util::GetNSString(message_id));
  }

  // Checks that triggering the action titled `message_id` requests
  // `removal_type` on the group, from the group cell.
  void ExpectActionRequestsGroupAction(int message_id,
                                       TabGroupRemovalType removal_type) {
    UIAction* action = GroupMenuAction(message_id);
    ASSERT_TRUE(action);
    [action performWithSender:nil target:nil];
    EXPECT_EQ(1, group_removal_handler_.removalRequestCount);
    EXPECT_EQ(removal_type, group_removal_handler_.lastRemovalType);
    EXPECT_EQ(group_, group_removal_handler_.lastGroup);
    EXPECT_EQ(cell_, group_removal_handler_.lastSourceView);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<const TabGroup> group_ = nullptr;
  TabCell* cell_;
  FakeContextMenuTabGroupRemovalHandler* group_removal_handler_;
  TabContextMenuHelper* helper_;
};

// Tests that the ungroup action of a non-shared group requests the ungroup
// group action.
TEST_F(TabContextMenuHelperGroupCellTest, UngroupRequestsGroupAction) {
  SetUpWithSharedGroupRole(/*role=*/std::nullopt);
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_UNGROUP,
                                  TabGroupRemovalType::kUngroup);
}

// Tests that the delete action of a non-shared group requests the delete group
// action.
TEST_F(TabContextMenuHelperGroupCellTest, DeleteRequestsGroupAction) {
  SetUpWithSharedGroupRole(/*role=*/std::nullopt);
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP));
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_DELETEGROUP,
                                  TabGroupRemovalType::kDelete);
}

// Tests that the leave action of a shared group, for a member, requests the
// leave shared group action.
TEST_F(TabContextMenuHelperGroupCellTest, LeaveSharedRequestsGroupAction) {
  SetUpWithSharedGroupRole(data_sharing::MemberRole::kMember);
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_UNGROUP));
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP));
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP,
                                  TabGroupRemovalType::kLeaveShared);
}

// Tests that the delete action of a shared group, for its owner, requests the
// delete shared group action.
TEST_F(TabContextMenuHelperGroupCellTest, DeleteSharedRequestsGroupAction) {
  SetUpWithSharedGroupRole(data_sharing::MemberRole::kOwner);
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_UNGROUP));
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP));
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP,
                                  TabGroupRemovalType::kDeleteShared);
}

// Tests that, in incognito, ungroup is the only group action offered among the
// ones requiring a confirmation.
TEST_F(TabContextMenuHelperGroupCellTest, IncognitoOnlyOffersUngroup) {
  SetUpWithSharedGroupRole(/*role=*/std::nullopt, /*incognito=*/true);
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETEGROUP));
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP));
  EXPECT_FALSE(GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP));
  ExpectActionRequestsGroupAction(IDS_IOS_CONTENT_CONTEXT_UNGROUP,
                                  TabGroupRemovalType::kUngroup);
}

// Tests that triggering a group action without `tabGroupRemovalHandler`, as for
// the helpers which never show group cells, does nothing.
TEST_F(TabContextMenuHelperGroupCellTest, NoHandlerDoesNothing) {
  SetUpWithSharedGroupRole(/*role=*/std::nullopt);
  helper_.tabGroupRemovalHandler = nil;
  UIAction* action = GroupMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETEGROUP);
  ASSERT_TRUE(action);
  [action performWithSender:nil target:nil];
  EXPECT_EQ(0, group_removal_handler_.removalRequestCount);
}

}  // namespace
