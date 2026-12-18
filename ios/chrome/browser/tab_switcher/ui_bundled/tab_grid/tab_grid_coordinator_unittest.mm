// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/memory/weak_ptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_mock_clock_override.h"
#import "base/test/test_timeouts.h"
#import "base/time/time.h"
#import "components/bookmarks/test/bookmark_test_helpers.h"
#import "components/sync/test/test_sync_service.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/bring_android_tabs/model/bring_android_tabs_to_ios_service_factory.h"
#import "ios/chrome/browser/browser_view/ui_bundled/fake_browser_view_controller.h"
#import "ios/chrome/browser/browser_view/ui_bundled/safe_area_provider.h"
#import "ios/chrome/browser/history/ui_bundled/history_coordinator.h"
#import "ios/chrome/browser/history/ui_bundled/history_coordinator_delegate.h"
#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_scene_agent.h"
#import "ios/chrome/browser/main/ui/browser_layout_view_controller.h"
#import "ios/chrome/browser/menu/ui_bundled/tab_context_menu_delegate.h"
#import "ios/chrome/browser/metrics/model/activity_reporter.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/sessions/model/ios_chrome_tab_restore_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/testing_factories.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/send_tab_to_self_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_scenario.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_mediator_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_coordinator_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/test/block_cleanup_test.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

@interface TestTabGridCoordinatorDelegate
    : NSObject <TabGridCoordinatorDelegate>
@property(nonatomic) BOOL didEndCalled;
@end

@implementation TestTabGridCoordinatorDelegate

@synthesize didEndCalled = _didEndCalled;
- (void)tabGrid:(TabGridCoordinator*)tabGrid
    shouldActivateBrowser:(Browser*)browser
             focusOmnibox:(BOOL)focusOmnibox {
  // No-op.
}

- (void)tabGridDismissTransitionDidEnd:(TabGridCoordinator*)tabGrid {
  self.didEndCalled = YES;
}

@end

// Category to allow access for testing.
@interface TabGridCoordinator (Testing) <GridMediatorDelegate,
                                         HistoryCoordinatorDelegate,
                                         TabContextMenuDelegate>
@property(nonatomic, readonly) UIViewController* viewController;
@property(nonatomic, strong, readonly) SharingCoordinator* sharingCoordinator;
@property(nonatomic, weak, readonly) BaseGridMediator* regularTabsMediator;
@property(nonatomic, weak, readonly) BaseGridMediator* incognitoTabsMediator;
@property(nonatomic, strong) HistoryCoordinator* historyCoordinator;
@end

namespace {

// Name of the directory where snapshots are saved.
const char kIdentifier[] = "Identifier";
const char kTestShareURL[] = "https://example.com/";
NSString* const kTestShareTitle = @"Example";

void AddAgentsToBrowser(Browser* browser) {
  SnapshotBrowserAgent::CreateForBrowser(browser);
  SnapshotBrowserAgent::FromBrowser(browser)->SetSessionID(kIdentifier);
}

class TabGridCoordinatorTest : public BlockCleanupTest {
 public:
  void SetUp() override {
    BlockCleanupTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeTabRestoreServiceFactory::GetInstance(),
        IOSChromeTabRestoreServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        BringAndroidTabsToIOSServiceFactory::GetInstance(),
        KeyedServiceTestingFactoryIOS{});
    profile_ = std::move(builder).Build();

    scene_state_ = [[SceneState alloc] init];
    scene_state_.window = scoped_window_.Get();

    bookmarks::test::WaitForBookmarkModelToLoad(
        ios::BookmarkModelFactory::GetForProfile(profile_.get()));

    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);

    // Set up SceneCommands mock.
    mock_application_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_application_handler_
                             forProtocol:@protocol(SceneCommands)];

    // Set up GeminiCommands mock.
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [dispatcher startDispatchingToTarget:mock_gemini_handler_
                             forProtocol:@protocol(GeminiCommands)];

    // Set up QuickDeleteCommands mock.
    mock_quick_delete_handler_ =
        OCMStrictProtocolMock(@protocol(QuickDeleteCommands));
    [dispatcher startDispatchingToTarget:mock_quick_delete_handler_
                             forProtocol:@protocol(QuickDeleteCommands)];

    AddAgentsToBrowser(browser_.get());

    incognito_browser_ = std::make_unique<TestBrowser>(
        profile_->GetOffTheRecordProfile(), scene_state_);

    AddAgentsToBrowser(incognito_browser_.get());

    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];

    IncognitoReauthSceneAgent* reauth_agent =
        [[IncognitoReauthSceneAgent alloc] init];
    [scene_state_ addAgent:reauth_agent];

    coordinator_ = [[TabGridCoordinator alloc]
        initWithSceneCommandsEndpoint:mock_scene_handler_
                       regularBrowser:browser_.get()
                      inactiveBrowser:browser_->CreateInactiveBrowser()
                     incognitoBrowser:incognito_browser_.get()];
    coordinator_.animationsDisabledForTesting = YES;

    delegate_ = [[TestTabGridCoordinatorDelegate alloc] init];
    coordinator_.delegate = delegate_;

    [coordinator_ start];

    root_view_controller_ = [[UIViewController alloc] init];
    scene_state_.window.rootViewController = root_view_controller_;
    UIViewController* tab_grid_vc = coordinator_.viewController;
    [root_view_controller_ addChildViewController:tab_grid_vc];
    tab_grid_vc.view.frame = root_view_controller_.view.bounds;
    tab_grid_vc.view.autoresizingMask =
        UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [root_view_controller_.view addSubview:tab_grid_vc.view];
    [tab_grid_vc didMoveToParentViewController:root_view_controller_];

    UIView* app_content_view =
        [[UIView alloc] initWithFrame:root_view_controller_.view.bounds];
    app_content_view.autoresizingMask =
        UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [root_view_controller_.view addSubview:app_content_view];
    [LayoutGuideCenterForScene(scene_state_) referenceView:app_content_view
                                                 underName:kAppContentGuide];

    normal_tab_view_controller_ = [[FakeBrowserViewController alloc] init];
    incognito_tab_view_controller_ = [[FakeBrowserViewController alloc] init];
    incognito_tab_view_controller_.view.frame = CGRectMake(40, 40, 10, 10);

    safe_area_provider_ =
        [[SafeAreaProvider alloc] initWithBrowser:browser_.get()];
    incognito_safe_area_provider_ =
        [[SafeAreaProvider alloc] initWithBrowser:incognito_browser_.get()];

    layout_view_controller_ = [[BrowserLayoutViewController alloc] init];
    layout_view_controller_.safeAreaProvider = safe_area_provider_;
    incognito_layout_view_controller_ =
        [[BrowserLayoutViewController alloc] init];
    incognito_layout_view_controller_.incognito = YES;
    incognito_layout_view_controller_.safeAreaProvider =
        incognito_safe_area_provider_;
    sharing_command_handlers_ = [[NSMutableArray alloc] init];
  }

  void TearDown() override {
    [coordinator_ stop];
    [view_controller_mock_ stopMocking];
    view_controller_mock_ = nil;
    scene_state_.window.rootViewController = nil;
    root_view_controller_ = nil;
  }

  UIViewController* GetViewController() { return coordinator_.viewController; }

  // Registers mock command handlers required to start `SharingCoordinator` on
  // `browser`, suppresses modal UI presentation on `GetViewController()`, and
  // marks the scene foreground-active.
  void PrepareForSharing(Browser* browser) {
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;
    if (!view_controller_mock_) {
      view_controller_mock_ = OCMPartialMock(GetViewController());
      OCMStub([view_controller_mock_ presentViewController:[OCMArg any]
                                                  animated:YES
                                                completion:[OCMArg any]]);
    }
    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    for (Protocol* protocol in @[
           @protocol(BrowserCoordinatorCommands),
           @protocol(FindInPageCommands),
           @protocol(SendTabToSelfCommands),
           @protocol(HelpCommands),
         ]) {
      id mock = OCMProtocolMock(protocol);
      [sharing_command_handlers_ addObject:mock];
      [dispatcher startDispatchingToTarget:mock forProtocol:protocol];
    }
  }

  // Rebuilds `incognito_browser_` and assigns it on `coordinator_`.
  void RebuildIncognitoBrowser() {
    incognito_browser_ = std::make_unique<TestBrowser>(
        profile_->GetOffTheRecordProfile(), scene_state_);
    AddAgentsToBrowser(incognito_browser_.get());
    coordinator_.incognitoBrowser = incognito_browser_.get();
  }

  // Shows the regular Tab Grid page and waits for it to become active.
  void ShowRegularTabGrid() {
    layout_view_controller_.browserViewController = normal_tab_view_controller_;
    [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                        incognito:NO
                                       completion:nil];
    [coordinator_ showTabGridPage:TabGridPageRegularTabs];
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool() {
          return coordinator_.tabGridActive;
        }));
  }

  // Installs a mock `HistoryCoordinator` returning `search_terms` that invokes
  // its dismissal completion synchronously and expects `-stop`.
  id SetUpMockHistoryCoordinator(NSString* search_terms) {
    id mock_history = OCMClassMock([HistoryCoordinator class]);
    OCMStub([mock_history searchTerms]).andReturn(search_terms);
    OCMStub([mock_history
        dismissWithCompletion:[OCMArg checkWithBlock:^BOOL(
                                          ProceduralBlock completion) {
          if (completion) {
            completion();
          }
          return YES;
        }]]);
    OCMExpect([mock_history stop]);
    coordinator_.historyCoordinator = mock_history;
    return mock_history;
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;

  // Browser for the coordinator.
  std::unique_ptr<Browser> browser_;

  // Command handler mocks. Kept alive by the fixture because the dispatcher
  // only holds weak references to its targets.
  id mock_application_handler_;
  id mock_gemini_handler_;
  id mock_quick_delete_handler_;
  // `SceneCommands` endpoint registered on the coordinator's own dispatcher.
  id mock_scene_handler_;
  // Mock command handlers registered for sharing tests; kept alive because
  // `CommandDispatcher` holds targets weakly.
  NSMutableArray* sharing_command_handlers_;
  // Partial mock suppressing UI presentation on `GetViewController()`.
  id view_controller_mock_;

  // Incognito browser for the coordinator.
  std::unique_ptr<Browser> incognito_browser_;

  // The scoped Window that will be used for the test.
  ScopedKeyWindow scoped_window_;

  // Parent view controller hosting `coordinator_.viewController`, standing in
  // for `SceneViewController`.
  UIViewController* root_view_controller_ = nil;

  // SceneState used in the test.
  SceneState* scene_state_;

  // The TabGridCoordinator that is under test. The test fixture hosts its
  // view controller in `root_view_controller_`.
  TabGridCoordinator* coordinator_;

  // Delegate for the coordinator's TabSwitcher interface.
  TestTabGridCoordinatorDelegate* delegate_;

  // The following view controllers are created by the test fixture and are
  // available for use in tests.
  FakeBrowserViewController* normal_tab_view_controller_;
  FakeBrowserViewController* incognito_tab_view_controller_;
  BrowserLayoutViewController* layout_view_controller_;
  BrowserLayoutViewController* incognito_layout_view_controller_;
  SafeAreaProvider* safe_area_provider_;
  SafeAreaProvider* incognito_safe_area_provider_;

  // Used to test logging the time spent in tab grid.
  base::HistogramTester histogram_tester_;
  base::ScopedMockClockOverride scoped_clock_;
};

// Tests that the tab grid view controller is the initial active view
// controller.
TEST_F(TabGridCoordinatorTest, InitialActiveViewController) {
  EXPECT_EQ(GetViewController(), coordinator_.activeViewController);
}

// Tests that it is possible to set a BrowserLayoutViewController without first
// setting a TabSwitcher.
TEST_F(TabGridCoordinatorTest, BrowserLayoutViewControllerBeforeTabSwitcher) {
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_EQ(normal_tab_view_controller_, coordinator_.activeViewController);

  // Now setting a TabSwitcher will make the switcher active.
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  bool tab_switcher_active = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return GetViewController() == coordinator_.activeViewController;
      });
  EXPECT_TRUE(tab_switcher_active);
}

// Test that on initial presentation, `showBrowserLayoutViewController` invokes
// the completion block.
TEST_F(TabGridCoordinatorTest, InitialShowBrowserLayoutInvokesCompletion) {
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  __block BOOL completion_called = NO;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:^{
                                       completion_called = YES;
                                     }];
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(normal_tab_view_controller_, coordinator_.activeViewController);
}

// Tests that it is possible to set a BrowserLayoutViewController after setting
// a TabSwitcher.
TEST_F(TabGridCoordinatorTest, BrowserLayoutViewControllerAfterTabSwitcher) {
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  EXPECT_EQ(GetViewController(), coordinator_.activeViewController);

  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_EQ(normal_tab_view_controller_, coordinator_.activeViewController);

  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  bool tab_switcher_active = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return GetViewController() == coordinator_.activeViewController;
      });
  EXPECT_TRUE(tab_switcher_active);
}

// Tests swapping between two BrowserLayoutViewControllers.
TEST_F(TabGridCoordinatorTest, SwapBrowserLayoutViewControllers) {
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_EQ(normal_tab_view_controller_, coordinator_.activeViewController);

  incognito_layout_view_controller_.browserViewController =
      incognito_tab_view_controller_;
  [coordinator_
      showBrowserLayoutViewController:incognito_layout_view_controller_
                            incognito:YES
                           completion:nil];
  EXPECT_EQ(incognito_tab_view_controller_, coordinator_.activeViewController);
}

// Tests calling showTabSwitcher twice in a row with the same VC.
TEST_F(TabGridCoordinatorTest, ShowTabSwitcherTwice) {
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  EXPECT_EQ(GetViewController(), coordinator_.activeViewController);

  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  EXPECT_EQ(GetViewController(), coordinator_.activeViewController);
}

// Tests calling showBrowserLayoutViewController twice in a row with the same
// VC.
TEST_F(TabGridCoordinatorTest, ShowBrowserLayoutViewControllerTwice) {
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_EQ(normal_tab_view_controller_, coordinator_.activeViewController);

  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_EQ(normal_tab_view_controller_, coordinator_.activeViewController);
}

// Tests that setting the active view controller work and that completion
// handlers are called properly after the new view controller is made active.
TEST_F(TabGridCoordinatorTest, CompletionHandlers) {
  // Setup: show the switcher.
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];

  // Tests that the completion handler is called when showing a browser layout
  // view controller. Tests that the delegate 'didEnd' method is also called.
  delegate_.didEndCalled = NO;
  __block BOOL completion_handler_was_called = NO;
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:^{
                                       completion_handler_was_called = YES;
                                     }];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), ^bool() {
        return completion_handler_was_called;
      }));
  ASSERT_TRUE(completion_handler_was_called);
  EXPECT_TRUE(delegate_.didEndCalled);

  // Tests that the completion handler is called when replacing an existing
  // browser layout view controller. Tests that the delegate 'didEnd' method is
  // *not* called.
  delegate_.didEndCalled = NO;
  incognito_layout_view_controller_.browserViewController =
      incognito_tab_view_controller_;
  [coordinator_
      showBrowserLayoutViewController:incognito_layout_view_controller_
                            incognito:YES
                           completion:^{
                             completion_handler_was_called = YES;
                           }];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), ^bool() {
        return completion_handler_was_called;
      }));
  ASSERT_TRUE(completion_handler_was_called);
  EXPECT_FALSE(delegate_.didEndCalled);
}

// Tests that the tab grid coordinator sizes its view controller to the window.
TEST_F(TabGridCoordinatorTest, SizeTabGridCoordinatorViewController) {
  ASSERT_NE(GetViewController().view.window, nil);
  CGRect rect = GetViewController().view.window.screen.bounds;
  EXPECT_TRUE(CGRectEqualToRect(rect, GetViewController().view.frame));
}

// Tests that the time spent in the tab grid is correctly logged.
TEST_F(TabGridCoordinatorTest, TimeSpentInTabGrid) {
  histogram_tester_.ExpectTotalCount("IOS.TabSwitcher.TimeSpent", 0);
  scoped_clock_.Advance(base::Minutes(1));
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  histogram_tester_.ExpectTotalCount("IOS.TabSwitcher.TimeSpent", 0);
  scoped_clock_.Advance(base::Seconds(20));
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  histogram_tester_.ExpectUniqueTimeSample("IOS.TabSwitcher.TimeSpent",
                                           base::Seconds(20), 1);
  histogram_tester_.ExpectTotalCount("IOS.TabSwitcher.TimeSpent", 1);
}

// Test that the tab grid coordinator reports the tab grid as the main interface
// correctly.
TEST_F(TabGridCoordinatorTest, tabGridActive) {
  // tabGridActive is false until the first appearance.
  EXPECT_FALSE(coordinator_.tabGridActive);

  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_FALSE(coordinator_.tabGridActive);

  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool() {
        return coordinator_.tabGridActive;
      }));
}

TEST_F(TabGridCoordinatorTest, ActivityReporting) {
  id mockInstance = OCMClassMock([ActivityReporterWithIncognito class]);
  [coordinator_ setValue:mockInstance forKey:@"activityReporter"];

  // Tab grid is initialized but not showing yet.
  // When showing tab grid page:
  OCMExpect([mockInstance reportActiveWithIncognito:YES]);
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  // When changing visible page to regular tabs page:
  OCMExpect([mockInstance reportActiveWithIncognito:NO]);
  [(id<TabGridViewControllerDelegate>)coordinator_
      tabGridViewController:nil
       didChangeCurrentPage:TabGridPageRegularTabs];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  // When dismissing tab grid:
  OCMExpect([mockInstance reportInactive]);
  layout_view_controller_.browserViewController = normal_tab_view_controller_;
  [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                      incognito:NO
                                     completion:nil];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  [coordinator_ setValue:nil forKey:@"activityReporter"];
  [mockInstance stopMocking];
}

// Tests that transitioning to the regular tab grid from an active incognito
// browser layout view controller completes cleanly without issues.
TEST_F(TabGridCoordinatorTest, CrossModeTransitionFromIncognitoToRegular) {
  [coordinator_ showTabGridPage:TabGridPageIncognitoTabs];
  incognito_layout_view_controller_.browserViewController =
      incognito_tab_view_controller_;
  [coordinator_
      showBrowserLayoutViewController:incognito_layout_view_controller_
                            incognito:YES
                           completion:nil];
  EXPECT_FALSE(coordinator_.tabGridActive);

  [coordinator_ showTabGridPage:TabGridPageRegularTabs];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool() {
        return coordinator_.tabGridActive;
      }));
}

// Tests that requesting the recent activity of a tab group that has already
// been destroyed doesn't present anything.
TEST_F(TabGridCoordinatorTest, ShowRecentActivityForDestroyedGroup) {
  auto tab_group = std::make_unique<TabGroup>(
      tab_groups::TabGroupId::GenerateNew(),
      tab_groups::TabGroupVisualData(u"Group",
                                     tab_groups::TabGroupColorId::kGrey));
  base::WeakPtr<const TabGroup> weak_tab_group = tab_group->GetWeakPtr();
  tab_group.reset();
  ASSERT_FALSE(weak_tab_group);
  ASSERT_FALSE(GetViewController().presentedViewController);

  id<TabGroupsCommands> tab_groups_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), TabGroupsCommands);
  [tab_groups_handler showRecentActivityForGroup:weak_tab_group];

  EXPECT_FALSE(GetViewController().presentedViewController);
}

// Tests that `-shareURL:title:scenario:fromView:incognito:` uses the
// incognito browser when `incognito` is YES.
TEST_F(TabGridCoordinatorTest, ShareURLFromContextMenuUsesIncognitoBrowser) {
  PrepareForSharing(incognito_browser_.get());
  UIView* anchor = GetViewController().view;

  [coordinator_ shareURL:GURL(kTestShareURL)
                   title:kTestShareTitle
                scenario:SharingScenario::TabGridItem
                fromView:anchor
               incognito:YES];
  SharingCoordinator* sharing_coordinator = coordinator_.sharingCoordinator;
  ASSERT_TRUE(sharing_coordinator);
  EXPECT_EQ(incognito_browser_.get(), sharing_coordinator.browser);
}

// Tests that `-shareURL:title:scenario:fromView:incognito:` uses the regular
// browser when `incognito` is NO.
TEST_F(TabGridCoordinatorTest, ShareURLFromContextMenuUsesRegularBrowser) {
  PrepareForSharing(browser_.get());
  UIView* anchor = GetViewController().view;

  [coordinator_ shareURL:GURL(kTestShareURL)
                   title:kTestShareTitle
                scenario:SharingScenario::TabGridItem
                fromView:anchor
               incognito:NO];
  SharingCoordinator* sharing_coordinator = coordinator_.sharingCoordinator;
  ASSERT_TRUE(sharing_coordinator);
  EXPECT_EQ(browser_.get(), sharing_coordinator.browser);
}

// Tests that `-baseGridMediator:shareURLs:anchor:` uses the incognito
// browser when called by `incognitoTabsMediator`.
TEST_F(TabGridCoordinatorTest, BaseGridMediatorShareURLsUsesIncognitoBrowser) {
  PrepareForSharing(incognito_browser_.get());
  UIView* anchor = GetViewController().view;
  URLWithTitle* item = [[URLWithTitle alloc] initWithURL:GURL(kTestShareURL)
                                                   title:kTestShareTitle];

  [coordinator_ baseGridMediator:coordinator_.incognitoTabsMediator
                       shareURLs:@[ item ]
                          anchor:anchor];
  SharingCoordinator* sharing_coordinator = coordinator_.sharingCoordinator;
  ASSERT_TRUE(sharing_coordinator);
  EXPECT_EQ(incognito_browser_.get(), sharing_coordinator.browser);
}

// Tests that `-baseGridMediator:shareURLs:anchor:` uses the regular browser
// when called by `regularTabsMediator`.
TEST_F(TabGridCoordinatorTest, BaseGridMediatorShareURLsUsesRegularBrowser) {
  PrepareForSharing(browser_.get());
  UIView* anchor = GetViewController().view;
  URLWithTitle* item = [[URLWithTitle alloc] initWithURL:GURL(kTestShareURL)
                                                   title:kTestShareTitle];

  [coordinator_ baseGridMediator:coordinator_.regularTabsMediator
                       shareURLs:@[ item ]
                          anchor:anchor];
  SharingCoordinator* sharing_coordinator = coordinator_.sharingCoordinator;
  ASSERT_TRUE(sharing_coordinator);
  EXPECT_EQ(browser_.get(), sharing_coordinator.browser);
}

// Tests that `-setIncognitoBrowser:` stops an active incognito
// `SharingCoordinator`.
TEST_F(TabGridCoordinatorTest,
       SetIncognitoBrowserStopsOffTheRecordSharingCoordinator) {
  PrepareForSharing(incognito_browser_.get());
  UIView* anchor = GetViewController().view;

  [coordinator_ shareURL:GURL(kTestShareURL)
                   title:kTestShareTitle
                scenario:SharingScenario::TabGridItem
                fromView:anchor
               incognito:YES];
  ASSERT_EQ(incognito_browser_.get(), coordinator_.sharingCoordinator.browser);

  coordinator_.incognitoBrowser = nullptr;
  EXPECT_EQ(nil, coordinator_.sharingCoordinator);

  // Restore an incognito browser before `TearDown()` stops the coordinator.
  RebuildIncognitoBrowser();
}

// Tests that `-setIncognitoBrowser:` preserves an active regular
// `SharingCoordinator`.
TEST_F(TabGridCoordinatorTest,
       SetIncognitoBrowserKeepsRegularSharingCoordinator) {
  PrepareForSharing(browser_.get());
  UIView* anchor = GetViewController().view;

  [coordinator_ shareURL:GURL(kTestShareURL)
                   title:kTestShareTitle
                scenario:SharingScenario::TabGridItem
                fromView:anchor
               incognito:NO];
  SharingCoordinator* regular_sharing_coordinator =
      coordinator_.sharingCoordinator;
  ASSERT_EQ(browser_.get(), regular_sharing_coordinator.browser);

  coordinator_.incognitoBrowser = nullptr;
  EXPECT_EQ(regular_sharing_coordinator, coordinator_.sharingCoordinator);

  RebuildIncognitoBrowser();
  EXPECT_EQ(regular_sharing_coordinator, coordinator_.sharingCoordinator);
}

// Tests that closing History when `completion` dismisses the Tab Grid (e.g.
// opening a link from History in a tab) does not restore TabGridMode::kSearch.
TEST_F(TabGridCoordinatorTest, CloseHistoryDoesNotRestoreSearchWhenDismissed) {
  ShowRegularTabGrid();
  id mock_history = SetUpMockHistoryCoordinator(@"example");

  id coordinator_mock = OCMPartialMock(coordinator_);
  OCMReject([coordinator_mock setActiveMode:TabGridMode::kSearch]);

  [coordinator_ closeHistoryWithCompletion:^{
    [coordinator_ showBrowserLayoutViewController:layout_view_controller_
                                        incognito:NO
                                       completion:nil];
  }];

  EXPECT_EQ(coordinator_.historyCoordinator, nil);
  EXPECT_FALSE(coordinator_.tabGridActive);
  EXPECT_OCMOCK_VERIFY(mock_history);
  EXPECT_OCMOCK_VERIFY(coordinator_mock);
  [coordinator_mock stopMocking];
  [mock_history stopMocking];
}

// Tests that closing History while staying in the Tab Grid restores
// TabGridMode::kSearch and preserves the search text.
TEST_F(TabGridCoordinatorTest, CloseHistoryRestoresSearchWhenTabGridVisible) {
  ShowRegularTabGrid();
  id mock_history = SetUpMockHistoryCoordinator(@"example");

  id coordinator_mock = OCMPartialMock(coordinator_);
  OCMExpect([coordinator_mock setActiveMode:TabGridMode::kSearch]);
  TabGridViewController* view_controller =
      base::apple::ObjCCastStrict<TabGridViewController>(
          coordinator_.viewController);
  id top_toolbar_mock = OCMPartialMock(view_controller.topToolbar);
  OCMExpect([top_toolbar_mock setSearchBarText:@"example"]);

  [coordinator_ closeHistoryWithCompletion:nil];

  EXPECT_EQ(coordinator_.historyCoordinator, nil);
  EXPECT_TRUE(coordinator_.tabGridActive);
  EXPECT_OCMOCK_VERIFY(mock_history);
  EXPECT_OCMOCK_VERIFY(coordinator_mock);
  EXPECT_OCMOCK_VERIFY(top_toolbar_mock);
  [top_toolbar_mock stopMocking];
  [coordinator_mock stopMocking];
  [mock_history stopMocking];
}

}  // namespace
