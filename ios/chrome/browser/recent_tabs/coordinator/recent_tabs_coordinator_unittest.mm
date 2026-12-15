// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/recent_tabs/coordinator/recent_tabs_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "components/prefs/pref_service.h"
#import "components/sessions/core/session_id.h"
#import "components/sessions/core/session_types.h"
#import "components/sessions/ios/ios_webstate_live_tab.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/signin/public/identity_manager/primary_account_mutator.h"
#import "components/sync/base/user_selectable_type.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/test/fake_data_type_controller_delegate.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync/test/test_sync_user_settings.h"
#import "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#import "components/sync_sessions/mock_session_sync_service.h"
#import "components/sync_sessions/session_sync_service.h"
#import "components/sync_sessions/synced_session.h"
#import "components/sync_user_events/global_id_mapper.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/recent_tabs/coordinator/recent_tabs_menu_helper.h"
#import "ios/chrome/browser/recent_tabs/ui/recent_tabs_menu_provider.h"
#import "ios/chrome/browser/recent_tabs/ui/recent_tabs_presentation_delegate.h"
#import "ios/chrome/browser/recent_tabs/ui/recent_tabs_table_view_controller.h"
#import "ios/chrome/browser/recent_tabs/ui/sessions_sync_user_state.h"
#import "ios/chrome/browser/sessions/model/ios_chrome_tab_restore_service_factory.h"
#import "ios/chrome/browser/sessions/model/live_tab_context_browser_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/session_sync_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/synced_sessions/model/distant_tab.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/chrome/test/block_cleanup_test.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

using testing::Return;

using FakeOpenTabsUIDelegate = sync_sessions::FakeOpenTabsUIDelegate;
using MockSessionSyncService = sync_sessions::MockSessionSyncService;

namespace {

constexpr char kForeignSessionTag[] = "foreign_session_tag";
constexpr char kTestURL[] = "http://www.example.com/";

class GlobalIdMapperMock : public syncer::GlobalIdMapper {
 public:
  GlobalIdMapperMock() {}
  ~GlobalIdMapperMock() {}

  MOCK_METHOD1(AddGlobalIdChangeObserver,
               void(syncer::GlobalIdChange callback));
  MOCK_CONST_METHOD1(GetLatestGlobalId, int64_t(int64_t global_id));
};

class RecentTabsTableCoordinatorTest : public BlockCleanupTest {
 public:
  RecentTabsTableCoordinatorTest()
      : no_error_(GoogleServiceAuthError::AuthErrorNone()),
        fake_controller_delegate_(syncer::SESSIONS) {}

 protected:
  void SetUp() override {
    BlockCleanupTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ios::FaviconServiceFactory::GetInstance(),
                              ios::FaviconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());

    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));

    builder.AddTestingFactory(
        SessionSyncServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<testing::NiceMock<MockSessionSyncService>>));
    builder.AddTestingFactory(
        IOSChromeTabRestoreServiceFactory::GetInstance(),
        IOSChromeTabRestoreServiceFactory::GetDefaultFactory());
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    scene_state_ = [[SceneState alloc] init];
    browser_ = std::make_unique<TestBrowser>(profile_, scene_state_);
    LiveTabContextBrowserAgent::CreateForBrowser(browser_.get());
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    mock_scene_handler_ = nil;
    mock_settings_commands_handler_ = nil;
    base_view_controller_ = nil;
    scene_state_ = nil;
    browser_.reset();
    sync_service_ = nullptr;
    profile_ = nullptr;

    BlockCleanupTest::TearDown();
  }

  void SetupSyncState(BOOL signed_in, BOOL has_foreign_sessions) {
    MockSessionSyncService* session_sync_service =
        static_cast<MockSessionSyncService*>(
            SessionSyncServiceFactory::GetForProfile(profile_));

    sync_service_ = static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_));

    if (!signed_in) {
      CHECK(!has_foreign_sessions);
      sync_service_->SetSignedOut();
    } else {
      sync_service_->SetSignedIn(signin::ConsentLevel::kSignin);
    }

    // Needed by SyncService's initialization.
    ON_CALL(*session_sync_service, GetControllerDelegate())
        .WillByDefault(Return(fake_controller_delegate_.GetWeakPtr()));
    ON_CALL(*session_sync_service, GetGlobalIdMapper())
        .WillByDefault(Return(&global_id_mapper_));

    if (signed_in) {
      AuthenticationService* authentication_service =
          AuthenticationServiceFactory::GetForProfile(profile_);

      FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];

      // Register a fake identity and set the expected capabilities.
      FakeSystemIdentityManager* system_identity_manager =
          FakeSystemIdentityManager::FromSystemIdentityManager(
              GetApplicationContext()->GetSystemIdentityManager());
      system_identity_manager->AddIdentity(identity);

      authentication_service->SignIn(
          identity, signin_metrics::AccessPoint::kResigninInfobar);
    }

    ON_CALL(*session_sync_service, GetOpenTabsUIDelegate())
        .WillByDefault(Return(&open_tabs_ui_delegate_));
    if (has_foreign_sessions) {
      open_tabs_ui_delegate_.AddTabToForeignSession(kForeignSessionTag,
                                                    GURL(kTestURL));
    }
  }

  void CreateController() {
    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];
    coordinator_ = [[RecentTabsCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
    mock_scene_handler_ =
        [OCMockObject mockForProtocol:@protocol(SceneCommands)];
    mock_settings_commands_handler_ =
        [OCMockObject mockForProtocol:@protocol(SettingsCommands)];

    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_settings_commands_handler_
                     forProtocol:@protocol(SettingsCommands)];

    [coordinator_ start];

    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::Milliseconds(100), ^bool {
          return base_view_controller_.presentedViewController != nil;
        }));
    base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(100));
  }

  // Adds a foreign tab that can be opened and returns it.
  sessions::SessionTab* AddForeignTab() {
    sessions::SessionTab* foreign_tab =
        open_tabs_ui_delegate_.AddTabToForeignSession(kForeignSessionTag,
                                                      GURL(kTestURL));
    foreign_tab->current_navigation_index = 0;
    return foreign_tab;
  }

  // Returns whether a recently closed tab reopen time is stored in `profile`'s
  // prefs.
  bool HasRecordedReopen(ProfileIOS* profile) const {
    return !profile->GetPrefs()
                ->GetTime(prefs::kIosRecentlyClosedLastReopenTime)
                .is_null();
  }

  // Returns whether a recently closed tab reopen time is stored in prefs.
  bool HasRecordedReopen() const { return HasRecordedReopen(profile_); }

  // Builds a context menu for `browser` and `item_type`, capturing
  // the Open in New Window completion block into `captured_completion`.
  void BuildContextMenu(Browser* browser,
                        RecentTabsMenuItemType item_type,
                        ProceduralBlock* captured_completion) {
    RecentTabsContextMenuHelper* helper =
        [[RecentTabsContextMenuHelper alloc] initWithBrowser:browser
                              recentTabsPresentationDelegate:nil
                                      tabContextMenuDelegate:nil];
    id mock_factory = OCMPartialMock([[BrowserActionFactory alloc]
        initWithBrowser:browser
               scenario:kMenuScenarioHistogramRecentTabsEntry]);
    id mock_factory_class = OCMClassMock([BrowserActionFactory class]);
    base::ScopedClosureRunner stop_mocking(base::BindOnce(
        [](id mock_factory_class, id mock_factory) {
          [mock_factory_class stopMocking];
          [mock_factory stopMocking];
        },
        mock_factory_class, mock_factory));
    OCMStub([mock_factory_class alloc]).andReturn(mock_factory);
    UIAction* dummy_action = [UIAction actionWithTitle:@""
                                                 image:nil
                                            identifier:nil
                                               handler:^(UIAction* action){
                                               }];
    __block ProceduralBlock local_completion = nil;
    OCMStub(
        [mock_factory
            actionToOpenInNewWindowWithURL:GURL(kTestURL)
                            activityOrigin:WindowActivityRecentTabsOrigin
                                completion:[OCMArg
                                               checkWithBlock:^BOOL(
                                                   ProceduralBlock completion) {
                                                 local_completion =
                                                     [completion copy];
                                                 return YES;
                                               }]])
        .ignoringNonObjectArgs()
        .andDo(^(NSInvocation* invocation) {
          const GURL* url = nullptr;
          [invocation getArgument:&url atIndex:2];
          EXPECT_TRUE(url);
          if (url) {
            EXPECT_EQ(*url, GURL(kTestURL));
          }
          WindowActivityOrigin origin = WindowActivityUnknownOrigin;
          [invocation getArgument:&origin atIndex:3];
          EXPECT_EQ(origin, WindowActivityRecentTabsOrigin);
        })
        .andReturn(dummy_action);

    TableViewURLItem* item = [[TableViewURLItem alloc] initWithType:0];
    item.URL = [[CrURL alloc] initWithGURL:GURL(kTestURL)];
    item.title = @"Example";
    UIView* view = [[UIView alloc] init];

    UIContextMenuConfiguration* configuration =
        [helper contextMenuConfigurationForItem:item
                                       fromView:view
                                       itemType:item_type];
    ASSERT_TRUE(configuration);
    UIContextMenuActionProvider action_provider =
        [configuration valueForKey:@"actionProvider"];
    ASSERT_TRUE(action_provider);
    UIMenu* menu = action_provider(@[]);
    EXPECT_TRUE(menu);
    EXPECT_TRUE([menu.children containsObject:dummy_action]);
    *captured_completion = local_completion;
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  GoogleServiceAuthError no_error_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;

  syncer::FakeDataTypeControllerDelegate fake_controller_delegate_;
  FakeOpenTabsUIDelegate open_tabs_ui_delegate_;
  testing::NiceMock<GlobalIdMapperMock> global_id_mapper_;
  std::unique_ptr<Browser> browser_;
  SceneState* scene_state_ = nil;

  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_ = nil;

  raw_ptr<syncer::TestSyncService> sync_service_ = nullptr;

  RecentTabsCoordinator* coordinator_ = nil;
  id<SceneCommands> mock_scene_handler_ = nil;
  id<SettingsCommands> mock_settings_commands_handler_ = nil;
};

TEST_F(RecentTabsTableCoordinatorTest, TestConstructorDestructor) {
  SetupSyncState(NO, NO);
  CreateController();
  EXPECT_TRUE(coordinator_);
}

TEST_F(RecentTabsTableCoordinatorTest, TestUserSignedOut) {
  // TODO(crbug.com/40603410): Actual test expectations are missing below.
  SetupSyncState(NO, NO);
  CreateController();
}

TEST_F(RecentTabsTableCoordinatorTest, TestUserSignedInWithoutSessions) {
  // TODO(crbug.com/40603410): Actual test expectations are missing below.
  SetupSyncState(YES, NO);
  CreateController();
}

TEST_F(RecentTabsTableCoordinatorTest, TestUserSignedInWithSessions) {
  // TODO(crbug.com/40603410): Actual test expectations are missing below.
  SetupSyncState(YES, YES);
  CreateController();
}

// Makes sure that the app don't crash when checking cells after -stop is
// called. This is done to prevent crbug.com/1469608 to regress.
TEST_F(RecentTabsTableCoordinatorTest, TestLoadFaviconAfterDisconnect) {
  SetupSyncState(YES, YES);
  CreateController();

  UINavigationController* navigation_controller =
      base::apple::ObjCCastStrict<UINavigationController>(
          base_view_controller_.presentedViewController);

  RecentTabsTableViewController* view_controller =
      base::apple::ObjCCastStrict<RecentTabsTableViewController>(
          navigation_controller.topViewController);

  [coordinator_ stop];

  for (NSInteger section_index = 0;
       section_index <
       [view_controller numberOfSectionsInTableView:view_controller.tableView];
       section_index++) {
    for (NSInteger row_index = 0;
         row_index < [view_controller tableView:view_controller.tableView
                          numberOfRowsInSection:section_index];
         row_index++) {
      [view_controller tableView:view_controller.tableView
           cellForRowAtIndexPath:[NSIndexPath indexPathForRow:row_index
                                                    inSection:section_index]];
    }
  }
}

// It's possible to tap on the history sync promo action button to show a new
// history sync screen, while the dismiss animation is being played for the
// previous History Sync screen.
// This test verifies that there's no crash in this case.
// See https://crbug.com/1470860.
TEST_F(RecentTabsTableCoordinatorTest, TestReopenHistorySyncWhenPreviousShown) {
  SetupSyncState(YES, NO);
  // Disable history and tabs settings to ensure that the History Sync
  // coordinator.
  sync_service_->GetUserSettings()->SetSelectedTypes(
      /* sync_everything */ false, {});
  CreateController();

  id<RecentTabsPresentationDelegate> delegate =
      static_cast<id<RecentTabsPresentationDelegate>>(coordinator_);
  [delegate showHistorySyncOptInAfterDedicatedSignIn:NO];
  [delegate showHistorySyncOptInAfterDedicatedSignIn:NO];
}

// Tests that opening all tabs from an unknown session does not crash.
TEST_F(RecentTabsTableCoordinatorTest, TestOpenAllTabsFromUnknownSession) {
  SetupSyncState(YES, YES);
  CreateController();

  id<RecentTabsPresentationDelegate> delegate =
      static_cast<id<RecentTabsPresentationDelegate>>(coordinator_);
  [delegate openAllTabsFromSession:"unknown_session_tag"];
}

// Tests that opening a recently closed tab records a reopen. The entry ID isn't
// a real closed tab, so this only checks that the reopen is recorded.
TEST_F(RecentTabsTableCoordinatorTest, OpenRecentlyClosedTabRecordsReopen) {
  SetupSyncState(NO, NO);
  CreateController();

  id<RecentTabsPresentationDelegate> delegate =
      static_cast<id<RecentTabsPresentationDelegate>>(coordinator_);
  [delegate openTabWithTabRestoreEntryId:SessionID::NewUnique()];
  EXPECT_TRUE(HasRecordedReopen());
}

// Tests that opening a recently closed tab in incognito does not record a
// reopen.
TEST_F(RecentTabsTableCoordinatorTest,
       OpenRecentlyClosedTabInIncognitoDoesNotRecordReopen) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  TestBrowser otr_browser(otr_profile, scene_state_);
  LiveTabContextBrowserAgent::CreateForBrowser(&otr_browser);
  // Start is not called because OTR profiles lack TabRestoreService.
  RecentTabsCoordinator* otr_coordinator =
      [[RecentTabsCoordinator alloc] initWithBaseViewController:nil
                                                        browser:&otr_browser];
  id<RecentTabsPresentationDelegate> delegate =
      static_cast<id<RecentTabsPresentationDelegate>>(otr_coordinator);
  [delegate openTabWithTabRestoreEntryId:SessionID::NewUnique()];
  EXPECT_FALSE(HasRecordedReopen());
  EXPECT_FALSE(HasRecordedReopen(otr_profile));
}

// Tests that opening a tab from another device doesn't record a reopen.
TEST_F(RecentTabsTableCoordinatorTest, OpenDistantTabDoesNotRecordReopen) {
  SetupSyncState(YES, NO);
  sessions::SessionTab* foreign_tab = AddForeignTab();
  CreateController();

  synced_sessions::DistantTab distant_tab;
  distant_tab.session_tag = kForeignSessionTag;
  distant_tab.tab_id = foreign_tab->tab_id;
  id<RecentTabsPresentationDelegate> delegate =
      static_cast<id<RecentTabsPresentationDelegate>>(coordinator_);
  [delegate openDistantTab:&distant_tab];
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
  EXPECT_FALSE(HasRecordedReopen());
}

// Tests that opening all tabs from another device doesn't record a reopen.
TEST_F(RecentTabsTableCoordinatorTest, OpenAllTabsDoesNotRecordReopen) {
  SetupSyncState(YES, NO);
  AddForeignTab();
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
  FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
  CreateController();

  id<RecentTabsPresentationDelegate> delegate =
      static_cast<id<RecentTabsPresentationDelegate>>(coordinator_);
  [delegate openAllTabsFromSession:kForeignSessionTag];
  EXPECT_EQ(1, FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
                   UrlLoadingBrowserAgent::FromBrowser(browser_.get()))
                   ->load_new_tab_call_count);
  EXPECT_FALSE(HasRecordedReopen());
}

// Tests that "Open in New Window" from the context menu records a reopen only
// for recently closed tabs in a regular profile.
TEST_F(RecentTabsTableCoordinatorTest,
       OpenInNewWindowContextMenuRecordsReopen) {
  if (!base::ios::IsMultipleScenesSupported()) {
    GTEST_SKIP() << "Multiple scenes not supported on this device.";
  }

  ProceduralBlock captured_completion = nil;
  BuildContextMenu(browser_.get(), RecentTabsMenuItemType::kDistantTab,
                   &captured_completion);
  EXPECT_FALSE(captured_completion);
  EXPECT_FALSE(HasRecordedReopen());

  {
    TestBrowser temp_browser(profile_, scene_state_);
    BuildContextMenu(&temp_browser, RecentTabsMenuItemType::kRecentlyClosedTab,
                     &captured_completion);
    ASSERT_TRUE(captured_completion);
  }
  captured_completion();
  EXPECT_FALSE(HasRecordedReopen());

  captured_completion = nil;
  BuildContextMenu(browser_.get(), RecentTabsMenuItemType::kRecentlyClosedTab,
                   &captured_completion);
  ASSERT_TRUE(captured_completion);
  captured_completion();
  EXPECT_TRUE(HasRecordedReopen());
}

// Tests that "Open in New Window" from the context menu in incognito does not
// record a reopen.
TEST_F(RecentTabsTableCoordinatorTest,
       OpenInNewWindowContextMenuInIncognitoDoesNotRecordReopen) {
  if (!base::ios::IsMultipleScenesSupported()) {
    GTEST_SKIP() << "Multiple scenes not supported on this device.";
  }

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  TestBrowser otr_browser(otr_profile, scene_state_);
  ProceduralBlock captured_completion = nil;
  BuildContextMenu(&otr_browser, RecentTabsMenuItemType::kRecentlyClosedTab,
                   &captured_completion);
  EXPECT_FALSE(captured_completion);
  EXPECT_FALSE(HasRecordedReopen());
  EXPECT_FALSE(HasRecordedReopen(otr_profile));
}

// Tests that the table view passes the right menu item type to the menu
// provider for recently closed and distant tab rows.
TEST_F(RecentTabsTableCoordinatorTest, ContextMenuForRowPassesMenuItemType) {
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  const GURL closed_url("http://www.closed.example.com/");
  navigation_manager->AddItem(closed_url, ui::PAGE_TRANSITION_LINK);
  web::FakeWebState web_state;
  web_state.SetNavigationManager(std::move(navigation_manager));
  web_state.SetBrowserState(profile_);
  ASSERT_TRUE(
      IOSChromeTabRestoreServiceFactory::GetForProfile(profile_)
          ->CreateHistoricalTab(
              sessions::IOSWebStateLiveTab::GetForWebState(&web_state), 0));

  SetupSyncState(YES, YES);
  CreateController();

  UINavigationController* navigation_controller =
      base::apple::ObjCCastStrict<UINavigationController>(
          base_view_controller_.presentedViewController);
  RecentTabsTableViewController* view_controller =
      base::apple::ObjCCastStrict<RecentTabsTableViewController>(
          navigation_controller.topViewController);

  UITableView* table_view = view_controller.tableView;
  ASSERT_EQ(2, [view_controller numberOfSectionsInTableView:table_view]);
  ASSERT_EQ(2, [view_controller tableView:table_view numberOfRowsInSection:0]);
  ASSERT_EQ(1, [view_controller tableView:table_view numberOfRowsInSection:1]);

  id mock_menu_provider =
      OCMStrictProtocolMock(@protocol(RecentTabsMenuProvider));
  view_controller.menuProvider = mock_menu_provider;
  UIContextMenuConfiguration* dummy_config =
      [[UIContextMenuConfiguration alloc] init];

  OCMExpect(
      [mock_menu_provider
          contextMenuConfigurationForItem:[OCMArg checkWithBlock:^BOOL(
                                                      TableViewURLItem* item) {
            return item.URL.gurl == closed_url;
          }]
                                 fromView:[OCMArg any]
                                 itemType:RecentTabsMenuItemType::
                                              kRecentlyClosedTab])
      .andReturn(dummy_config);
  EXPECT_EQ(dummy_config,
            [view_controller tableView:table_view
                contextMenuConfigurationForRowAtIndexPath:[NSIndexPath
                                                              indexPathForRow:0
                                                                    inSection:0]
                                                    point:CGPointZero]);

  // "Show Full History" row has no context menu.
  EXPECT_FALSE([view_controller tableView:table_view
      contextMenuConfigurationForRowAtIndexPath:[NSIndexPath indexPathForRow:1
                                                                   inSection:0]
                                          point:CGPointZero]);

  OCMExpect(
      [mock_menu_provider
          contextMenuConfigurationForItem:[OCMArg checkWithBlock:^BOOL(
                                                      TableViewURLItem* item) {
            return item.URL.gurl == GURL(kTestURL);
          }]
                                 fromView:[OCMArg any]
                                 itemType:RecentTabsMenuItemType::kDistantTab])
      .andReturn(dummy_config);
  EXPECT_EQ(dummy_config,
            [view_controller tableView:table_view
                contextMenuConfigurationForRowAtIndexPath:[NSIndexPath
                                                              indexPathForRow:0
                                                                    inSection:1]
                                                    point:CGPointZero]);

  EXPECT_OCMOCK_VERIFY(mock_menu_provider);
}

}  // namespace
