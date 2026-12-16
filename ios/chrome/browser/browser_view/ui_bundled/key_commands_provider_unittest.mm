// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_view/ui_bundled/key_commands_provider.h"

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/browser/bookmark_node.h"
#import "components/bookmarks/common/bookmark_metrics.h"
#import "components/bookmarks/test/bookmark_test_helpers.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/lens/model/lens_browser_agent.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper_delegate.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/sessions/model/fake_tab_restore_service.h"
#import "ios/chrome/browser/sessions/model/ios_chrome_tab_restore_browser_agent.h"
#import "ios/chrome/browser/sessions/model/ios_chrome_tab_restore_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_lock_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/download_list_commands.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/omnibox_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/page_side_swipe_commands.h"
#import "ios/chrome/browser/shared/public/commands/reading_list_add_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/browser/web/model/web_navigation_util.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/user_feedback/user_feedback_api.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "third_party/ocmock/ocmock_extensions.h"
#import "ui/base/l10n/l10n_util.h"

class KeyCommandsProviderTest : public PlatformTest {
 protected:
  KeyCommandsProviderTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(IOSChromeTabRestoreServiceFactory::GetInstance(),
                              FakeTabRestoreService::GetTestingFactory());
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();
    scene_state_ = [[SceneState alloc] init];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    LensBrowserAgent::CreateForBrowser(browser_.get());
    WebNavigationBrowserAgent::CreateForBrowser(browser_.get());

    bookmark_model_ = ios::BookmarkModelFactory::GetForProfile(profile_.get());
    bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model_);
    provider_ = [[KeyCommandsProvider alloc] initWithBrowser:browser_.get()];

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    mock_browser_coordinator_commands_handler_ =
        OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
    [dispatcher
        startDispatchingToTarget:mock_browser_coordinator_commands_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];

    mock_page_side_swipe_commands_handler_ =
        OCMStrictProtocolMock(@protocol(PageSideSwipeCommands));
    [dispatcher startDispatchingToTarget:mock_page_side_swipe_commands_handler_
                             forProtocol:@protocol(PageSideSwipeCommands)];
  }
  ~KeyCommandsProviderTest() override {}

  web::FakeWebState* InsertNewWebState(int index) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    int insertedIndex = web_state_list()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(index).Activate());
    return static_cast<web::FakeWebState*>(
        web_state_list()->GetWebStateAt(insertedIndex));
  }

  void CloseWebState(int index) {
    web_state_list()->CloseWebStateAt(index,
                                      WebStateList::ClosingReason::kDefault);
  }

  // Checks that `view_controller_` can perform the `action` with the given
  // `sender`.
  bool CanPerform(NSString* action, id sender) {
    return [provider_ canPerformAction:NSSelectorFromString(action)
                            withSender:sender];
  }

  // Checks that `view_controller_` can perform the `action`. The sender is set
  // to nil when performing this check.
  bool CanPerform(NSString* action) { return CanPerform(action, nil); }

  // Creates a web state with a back list with 2 elements.
  web::FakeWebState* InsertNewWebPageWithMultipleEntries(int index) {
    std::unique_ptr<web::FakeWebState> web_state =
        std::make_unique<web::FakeWebState>();

    std::unique_ptr<web::FakeNavigationManager> navigation_manager =
        std::make_unique<web::FakeNavigationManager>();
    GURL url1("http:/test1.test/");
    navigation_manager->AddItem(url1, ui::PageTransition::PAGE_TRANSITION_LINK);
    GURL url2("http:/test2.test/");
    navigation_manager->AddItem(url2, ui::PageTransition::PAGE_TRANSITION_LINK);
    GURL url3("http:/test3.test/");
    navigation_manager->AddItem(url3, ui::PageTransition::PAGE_TRANSITION_LINK);

    web_state->SetNavigationManager(std::move(navigation_manager));
    web_state->SetBrowserState(profile_.get());

    int insertedIndex = web_state_list()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(index).Activate());
    return static_cast<web::FakeWebState*>(
        web_state_list()->GetWebStateAt(insertedIndex));
  }

  // Creates a FakeWebState with a navigation history containing exactly only
  // the given `url`.
  std::unique_ptr<web::FakeWebState> CreateFakeWebStateWithURL(
      const GURL& url) {
    auto web_state = std::make_unique<web::FakeWebState>();
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->AddItem(url, ui::PAGE_TRANSITION_LINK);
    navigation_manager->SetLastCommittedItem(
        navigation_manager->GetItemAtIndex(0));
    web_state->SetNavigationManager(std::move(navigation_manager));
    web_state->SetBrowserState(profile_.get());
    web_state->SetNavigationItemCount(1);
    web_state->SetCurrentURL(url);
    return web_state;
  }

  void ExpectUMA(NSString* action, const std::string& user_action) {
    ASSERT_EQ(user_action_tester_.GetActionCount(user_action), 0);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
    [provider_ performSelector:NSSelectorFromString(action)];
#pragma clang diagnostic pop
    EXPECT_EQ(user_action_tester_.GetActionCount(user_action), 1);
  }

  WebStateList* web_state_list() { return browser_->GetWebStateList(); }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  SceneState* scene_state_;
  base::UserActionTester user_action_tester_;
  raw_ptr<bookmarks::BookmarkModel> bookmark_model_;
  KeyCommandsProvider* provider_;
  OCMockObject<BrowserCoordinatorCommands>*
      mock_browser_coordinator_commands_handler_;
  OCMockObject<PageSideSwipeCommands>* mock_page_side_swipe_commands_handler_;
};

// Checks that KeyCommandsProvider returns key commands.
TEST_F(KeyCommandsProviderTest, ReturnsKeyCommands) {
  EXPECT_NE(0u, provider_.keyCommands.count);
  bool has_close_tab = false;
  for (UIKeyCommand* command in provider_.keyCommands) {
    if (command.action == @selector(keyCommand_closeTab)) {
      has_close_tab = true;
      EXPECT_TRUE(command.wantsPriorityOverSystemBehavior);
      break;
    }
  }
  EXPECT_TRUE(has_close_tab);
}

#pragma mark - Responder Chain Tests

// Checks that the nextResponder is nil by default.
TEST_F(KeyCommandsProviderTest, NextResponderUnset) {
  EXPECT_EQ(provider_.nextResponder, nil);
}

// Checks that the nextResponder is correctly set.
TEST_F(KeyCommandsProviderTest, NextResponderSet) {
  UIResponder* responder = [[UIResponder alloc] init];

  [provider_ respondBetweenViewController:nil andResponder:responder];

  EXPECT_EQ(provider_.nextResponder, responder);
}

// Checks that nextResponder is reset to nil.
TEST_F(KeyCommandsProviderTest, NextResponderReset) {
  UIResponder* responder = [[UIResponder alloc] init];
  [provider_ respondBetweenViewController:nil andResponder:responder];
  ASSERT_EQ(provider_.nextResponder, responder);

  [provider_ respondBetweenViewController:nil andResponder:nil];

  EXPECT_EQ(provider_.nextResponder, nil);
}

#pragma mark - CanPerform Tests

// Checks whether KeyCommandsProvider can perform the actions that are always
// available.
TEST_F(KeyCommandsProviderTest, CanPerform_AlwaysAvailableActions) {
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewRegularTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewIncognitoTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_showSettings"));
  EXPECT_TRUE(CanPerform(@"keyCommand_showReadingList"));
  EXPECT_TRUE(CanPerform(@"keyCommand_goToTabGrid"));
}

// Test whether KeyCommandsProvider can perform the open new window actions
// based on `scene_state_.multipleScenesAvailable`.
TEST_F(KeyCommandsProviderTest, CanPerform_OpenNewWindowActions) {
  scene_state_.multipleScenesAvailable = NO;
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewWindow"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoWindow"));

  scene_state_.multipleScenesAvailable = YES;
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewWindow"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewIncognitoWindow"));
}

// Checks whether KeyCommandsProvider can perform the actions that are always
// available when there is a presented view controller.
TEST_F(KeyCommandsProviderTest,
       CanPerform_AlwaysAvailableActions_PresentedViewController) {
  UIViewController* viewController = [[UIViewController alloc] init];
  [GetAnyKeyWindow() addSubview:viewController.view];
  [provider_ respondBetweenViewController:viewController andResponder:nil];
  UIViewController* presentedViewController = [[UIViewController alloc] init];
  [viewController presentViewController:presentedViewController
                               animated:NO
                             completion:nil];

  EXPECT_FALSE(CanPerform(@"keyCommand_openNewTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewRegularTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewWindow"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoWindow"));
  EXPECT_FALSE(CanPerform(@"keyCommand_showSettings"));
  EXPECT_FALSE(CanPerform(@"keyCommand_showReadingList"));
  EXPECT_FALSE(CanPerform(@"keyCommand_goToTabGrid"));
}

// Checks whether KeyCommandsProvider can perform the actions that are only
// available when there are tabs.
TEST_F(KeyCommandsProviderTest, CanPerform_TabsActions) {
  // No tabs.
  ASSERT_EQ(web_state_list()->count(), 0);
  NSArray<NSString*>* actions = @[
    @"keyCommand_openLocation",    @"keyCommand_closeTab",
    @"keyCommand_showBookmarks",   @"keyCommand_reload",
    @"keyCommand_voiceSearch",     @"keyCommand_stop",
    @"keyCommand_showHelp",        @"keyCommand_showDownloads",
    @"keyCommand_select1",         @"keyCommand_select2",
    @"keyCommand_select3",         @"keyCommand_select4",
    @"keyCommand_select5",         @"keyCommand_select6",
    @"keyCommand_select7",         @"keyCommand_select8",
    @"keyCommand_select9",         @"keyCommand_showNextTab",
    @"keyCommand_showPreviousTab",
  ];
  for (NSString* action in actions) {
    EXPECT_FALSE(CanPerform(action));
  }

  // Open a tab.
  InsertNewWebState(0);
  for (NSString* action in actions) {
    EXPECT_TRUE(CanPerform(action));
  }

  // Close the tab.
  CloseWebState(0);
  for (NSString* action in actions) {
    EXPECT_FALSE(CanPerform(action));
  }
}

// Checks whether KeyCommandsProvider can perform the actions that are only
// available when there are tabs and Find in Page is available. Ensure that Find
// Next and Find Previous are not shown.
TEST_F(KeyCommandsProviderTest, CanPerform_FindInPageActions) {
  // No tabs.
  ASSERT_EQ(web_state_list()->count(), 0);
  EXPECT_FALSE(CanPerform(@"keyCommand_find"));
  EXPECT_FALSE(CanPerform(@"keyCommand_findNext"));
  EXPECT_FALSE(CanPerform(@"keyCommand_findPrevious"));

  // Open a tab.
  web::FakeWebState* web_state = InsertNewWebState(0);

  NewTabPageTabHelper::CreateForWebState(web_state);
  FindTabHelper::CreateForWebState(web_state);
  EXPECT_TRUE(CanPerform(@"keyCommand_find"));

  // Find UI active.
  id mock_fullscreen_handler = OCMProtocolMock(@protocol(FullscreenCommands));
  FindTabHelper* helper = FindTabHelper::FromWebState(web_state);
  helper->SetFullscreenHandler(mock_fullscreen_handler);
  helper->SetFindUIActive(YES);
  EXPECT_TRUE(CanPerform(@"keyCommand_findNext"));
  EXPECT_TRUE(CanPerform(@"keyCommand_findPrevious"));

  helper->SetFindUIActive(NO);
  EXPECT_FALSE(CanPerform(@"keyCommand_findNext"));
  EXPECT_FALSE(CanPerform(@"keyCommand_findPrevious"));

  // Close the tab.
  CloseWebState(0);
  EXPECT_FALSE(CanPerform(@"keyCommand_find"));
}

// Checks whether KeyCommandsProvider can perform the actions that are only
// available when there are tabs and text is being edited.
TEST_F(KeyCommandsProviderTest, CanPerform_EditingTextActions) {
  // back_2 and forward_2 conflict with text editing commands, so they should be
  // ignored.
  UIKeyCommand* back_2 = UIKeyCommand.cr_back_2;
  UIKeyCommand* forward_2 = UIKeyCommand.cr_forward_2;
  // No tabs.
  ASSERT_EQ(web_state_list()->count(), 0);

  EXPECT_FALSE(CanPerform(@"keyCommand_back"));
  EXPECT_FALSE(CanPerform(@"keyCommand_forward"));
  EXPECT_FALSE(CanPerform(@"keyCommand_back", back_2));
  EXPECT_FALSE(CanPerform(@"keyCommand_forward", forward_2));

  // Add one with back and forward list not empty.
  web::FakeWebState* web_state = InsertNewWebPageWithMultipleEntries(0);
  // Ensure you have go back and go forward enabled.
  web_navigation_util::GoBack(web_state);

  EXPECT_TRUE(CanPerform(@"keyCommand_back"));
  EXPECT_TRUE(CanPerform(@"keyCommand_forward"));
  EXPECT_TRUE(CanPerform(@"keyCommand_back", back_2));
  EXPECT_TRUE(CanPerform(@"keyCommand_forward", forward_2));

  // Focus a text field.
  UITextField* textField = [[UITextField alloc] init];
  [GetAnyKeyWindow() addSubview:textField];
  [textField becomeFirstResponder];

  EXPECT_TRUE(CanPerform(@"keyCommand_back"));
  EXPECT_TRUE(CanPerform(@"keyCommand_forward"));
  EXPECT_FALSE(CanPerform(@"keyCommand_back", back_2));
  EXPECT_FALSE(CanPerform(@"keyCommand_forward", forward_2));

  // Reset the first responder.
  [textField resignFirstResponder];

  EXPECT_TRUE(CanPerform(@"keyCommand_back"));
  EXPECT_TRUE(CanPerform(@"keyCommand_forward"));
  EXPECT_TRUE(CanPerform(@"keyCommand_back", back_2));
  EXPECT_TRUE(CanPerform(@"keyCommand_forward", forward_2));

  // Close the tab.
  CloseWebState(0);

  EXPECT_FALSE(CanPerform(@"keyCommand_back"));
  EXPECT_FALSE(CanPerform(@"keyCommand_forward"));
  EXPECT_FALSE(CanPerform(@"keyCommand_back", back_2));
  EXPECT_FALSE(CanPerform(@"keyCommand_forward", forward_2));
}

// Tests that keyCommand_closeTab can be performed when text is being edited,
// as long as tabs are present.
TEST_F(KeyCommandsProviderTest, CanPerform_CloseTabWhileEditingText) {
  // No tabs.
  ASSERT_EQ(web_state_list()->count(), 0);
  EXPECT_FALSE(CanPerform(@"keyCommand_closeTab"));

  // Add a tab.
  InsertNewWebState(0);
  EXPECT_TRUE(CanPerform(@"keyCommand_closeTab"));

  // Focus a text field to simulate editing text (such as in the omnibox).
  UITextField* textField = [[UITextField alloc] init];
  [GetAnyKeyWindow() addSubview:textField];
  [textField becomeFirstResponder];

  EXPECT_TRUE(CanPerform(@"keyCommand_closeTab"));

  // Clean up.
  [textField resignFirstResponder];
  [textField removeFromSuperview];
}

// Checks whether KeyCommandsProvider can perform the actions that are only
// available when there are tabs and it is a http or https page.
TEST_F(KeyCommandsProviderTest, CanPerform_ActionsInHttpPage) {
  // No tabs.
  ASSERT_EQ(web_state_list()->count(), 0);
  NSArray<NSString*>* actions =
      @[ @"keyCommand_addToBookmarks", @"keyCommand_addToReadingList" ];
  for (NSString* action in actions) {
    EXPECT_FALSE(CanPerform(action));
  }

  // Open a New Tab Page (NTP) tab which is not a http or https page.
  std::unique_ptr<web::FakeNavigationManager> fake_navigation_manager =
      std::make_unique<web::FakeNavigationManager>();

  std::unique_ptr<web::NavigationItem> pending_item =
      web::NavigationItem::Create();
  pending_item->SetURL(GURL(kChromeUIAboutNewTabURL));

  fake_navigation_manager->SetPendingItem(pending_item.get());
  std::unique_ptr<web::FakeWebState> fake_web_state =
      std::make_unique<web::FakeWebState>();

  GURL url(kChromeUINewTabURL);
  fake_web_state->SetVisibleURL(url);
  fake_web_state->SetNavigationManager(std::move(fake_navigation_manager));
  fake_web_state->SetBrowserState(profile_.get());

  id delegate = OCMProtocolMock(@protocol(NewTabPageTabHelperDelegate));

  NewTabPageTabHelper::CreateForWebState(fake_web_state.get());
  NewTabPageTabHelper* ntp_helper =
      NewTabPageTabHelper::FromWebState(fake_web_state.get());
  ntp_helper->SetDelegate(delegate);

  // Ensure that the actions are not available when the tab is a NTP.
  ASSERT_TRUE(IsVisibleURLNewTabPage(fake_web_state.get()));
  ASSERT_FALSE(url.SchemeIsHTTPOrHTTPS());
  for (NSString* action in actions) {
    EXPECT_FALSE(CanPerform(action));
  }

  // Open a second tab which is a http one.
  web::FakeWebState* second_tab_web_state = InsertNewWebState(1);
  GURL http_url("http://foo/");
  second_tab_web_state->SetVisibleURL(http_url);

  // Ensure that the actions are available.
  ASSERT_TRUE(http_url.SchemeIsHTTPOrHTTPS());
  for (NSString* action in actions) {
    EXPECT_TRUE(CanPerform(action));
  }
}

// Checks whether KeyCommandsProvider can perform the actions that are only
// available when there are back or forward navigations.
TEST_F(KeyCommandsProviderTest, CanPerform_BackForwardWithMultipleEntries) {
  web::FakeWebState* web_state = InsertNewWebPageWithMultipleEntries(0);

  NSString* goBackActions = @"keyCommand_back";
  NSString* goForwardActions = @"keyCommand_forward";

  EXPECT_TRUE(CanPerform(goBackActions));
  EXPECT_FALSE(CanPerform(goForwardActions));

  web_navigation_util::GoBack(web_state);
  EXPECT_TRUE(CanPerform(goBackActions));
  EXPECT_TRUE(CanPerform(goForwardActions));

  web_navigation_util::GoBack(web_state);
  EXPECT_FALSE(CanPerform(goBackActions));
  EXPECT_TRUE(CanPerform(goForwardActions));

  web_navigation_util::GoForward(web_state);
  EXPECT_TRUE(CanPerform(goBackActions));
  EXPECT_TRUE(CanPerform(goForwardActions));

  web_navigation_util::GoForward(web_state);
  EXPECT_TRUE(CanPerform(goBackActions));
  EXPECT_FALSE(CanPerform(goForwardActions));
}

// Checks whether KeyCommandsProvider can perform the actions that are only
// available when there are at least one closed tab.
TEST_F(KeyCommandsProviderTest, CanPerform_ReopenLastClosedTab) {
  IOSChromeTabRestoreBrowserAgent::CreateForBrowser(browser_.get());
  // No tabs.
  ASSERT_EQ(web_state_list()->count(), 0);
  EXPECT_FALSE(CanPerform(@"keyCommand_reopenLastClosedTab"));

  // Add three new tabs.
  auto web_state1 = CreateFakeWebStateWithURL(GURL("https://test/url1"));
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state1), WebStateList::InsertionParams::AtIndex(0));
  auto web_state2 = CreateFakeWebStateWithURL(GURL("https://test/url2"));
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state2), WebStateList::InsertionParams::AtIndex(1));
  auto web_state3 = CreateFakeWebStateWithURL(GURL("https://test/url3"));
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state3), WebStateList::InsertionParams::AtIndex(2));
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_FALSE(CanPerform(@"keyCommand_reopenLastClosedTab"));

  // Close a tab.
  CloseWebState(1);
  EXPECT_TRUE(CanPerform(@"keyCommand_reopenLastClosedTab"));
}

// Checks whether KeyCommandsProvider supports user feedback.
TEST_F(KeyCommandsProviderTest, CanPerform_ReportAnIssue) {
  EXPECT_EQ(CanPerform(@"keyCommand_reportAnIssue"),
            ios::provider::IsUserFeedbackSupported());
}

// Checks that openNewRegularTab doesn't open a tab when regular tabs are
// disabled by policy.
TEST_F(KeyCommandsProviderTest,
       CanPerform_OpenNewIncognitoTab_DisabledByPolicy) {
  // Disable regular tabs with policy.
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kForced)));

  // Verify that the regular tabs can't be opened.
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewRegularTab"));

  // Verify that incognito tab can still be opened as a sanity check.
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewIncognitoTab"));
}

// Checks that openNewIncognitoTab doesn't open a tab when incognito tabs are
// disabled by policy.
TEST_F(KeyCommandsProviderTest, CanPerform_OpenNewRegularTab_DisabledByPolicy) {
  // Disable regular tabs with policy.
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kDisabled)));

  // Verify that incognito tabs can't be opened.
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoTab"));

  // Verify that regular tabs can still be opened as a sanity check.
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewRegularTab"));
}

// Checks the showHistory logic based on an regular profile.
TEST_F(KeyCommandsProviderTest, ShowHistory_RegularBrowserState) {
  NSString* showHistoryCommand = @"keyCommand_showHistory";
  EXPECT_FALSE(CanPerform(showHistoryCommand));
  // Open a tab.
  InsertNewWebState(0);
  EXPECT_TRUE(CanPerform(showHistoryCommand));
  // Close the tab.
  CloseWebState(0);
  EXPECT_FALSE(CanPerform(showHistoryCommand));
}

// Checks the showHistory logic based on an incognito profile.
TEST_F(KeyCommandsProviderTest, ShowHistory_IncognitoBrowserState) {
  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  browser_ = std::make_unique<TestBrowser>(incognito_profile);
  provider_ = [[KeyCommandsProvider alloc] initWithBrowser:browser_.get()];

  NSString* showHistoryCommand = @"keyCommand_showHistory";
  EXPECT_FALSE(CanPerform(showHistoryCommand));
  // Open a tab.
  InsertNewWebState(0);
  // This condition should be TRUE in regular but FALSE in incognito.
  EXPECT_FALSE(CanPerform(showHistoryCommand));
}

// Checks the Clear Browsing Data logic based on an regular profile.
TEST_F(KeyCommandsProviderTest, clearBrowsingData_RegularBrowserState) {
  EXPECT_TRUE(CanPerform(@"keyCommand_clearBrowsingData"));
}

// Checks the Clear Browsing Data logic based on an incognito profile.
TEST_F(KeyCommandsProviderTest, clearBrowsingData_IncognitoBrowserState) {
  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  browser_ = std::make_unique<TestBrowser>(incognito_profile);
  provider_ = [[KeyCommandsProvider alloc] initWithBrowser:browser_.get()];

  // This condition should be TRUE in regular but FALSE in incognito.
  EXPECT_FALSE(CanPerform(@"keyCommand_clearBrowsingData"));
}

#pragma mark - Metrics Tests

// Checks that metrics are correctly reported.
TEST_F(KeyCommandsProviderTest, Metrics) {
  ExpectUMA(@"keyCommand_openNewTab", "MobileKeyCommandOpenNewTab");
  ExpectUMA(@"keyCommand_openNewRegularTab",
            "MobileKeyCommandOpenNewRegularTab");
  ExpectUMA(@"keyCommand_openNewIncognitoTab",
            "MobileKeyCommandOpenNewIncognitoTab");
  ExpectUMA(@"keyCommand_openNewWindow", "MobileKeyCommandOpenNewWindow");
  ExpectUMA(@"keyCommand_openNewIncognitoWindow",
            "MobileKeyCommandOpenNewIncognitoWindow");
  ExpectUMA(@"keyCommand_reopenLastClosedTab",
            "MobileKeyCommandReopenLastClosedTab");
  ExpectUMA(@"keyCommand_find", "MobileKeyCommandFind");
  ExpectUMA(@"keyCommand_findNext", "MobileKeyCommandFindNext");
  ExpectUMA(@"keyCommand_findPrevious", "MobileKeyCommandFindPrevious");
  ExpectUMA(@"keyCommand_openLocation", "MobileKeyCommandOpenLocation");
  ExpectUMA(@"keyCommand_closeTab", "MobileKeyCommandCloseTab");
  ExpectUMA(@"keyCommand_showNextTab", "MobileKeyCommandShowNextTab");
  ExpectUMA(@"keyCommand_showPreviousTab", "MobileKeyCommandShowPreviousTab");
  ExpectUMA(@"keyCommand_showBookmarks", "MobileKeyCommandShowBookmarks");
  ExpectUMA(@"keyCommand_addToBookmarks", "MobileKeyCommandAddToBookmarks");
  ExpectUMA(@"keyCommand_reload", "MobileKeyCommandReload");
  ExpectUMA(@"keyCommand_back", "MobileKeyCommandBack");
  ExpectUMA(@"keyCommand_forward", "MobileKeyCommandForward");
  ExpectUMA(@"keyCommand_showHistory", "MobileKeyCommandShowHistory");
  ExpectUMA(@"keyCommand_voiceSearch", "MobileKeyCommandVoiceSearch");
  ExpectUMA(@"keyCommand_showSettings", "MobileKeyCommandShowSettings");
  ExpectUMA(@"keyCommand_stop", "MobileKeyCommandStop");
  ExpectUMA(@"keyCommand_showHelp", "MobileKeyCommandShowHelp");
  ExpectUMA(@"keyCommand_showDownloads", "MobileKeyCommandShowDownloads");
  ExpectUMA(@"keyCommand_select1", "MobileKeyCommandShowFirstTab");
  ExpectUMA(@"keyCommand_select2", "MobileKeyCommandShowTab2");
  ExpectUMA(@"keyCommand_select3", "MobileKeyCommandShowTab3");
  ExpectUMA(@"keyCommand_select4", "MobileKeyCommandShowTab4");
  ExpectUMA(@"keyCommand_select5", "MobileKeyCommandShowTab5");
  ExpectUMA(@"keyCommand_select6", "MobileKeyCommandShowTab6");
  ExpectUMA(@"keyCommand_select7", "MobileKeyCommandShowTab7");
  ExpectUMA(@"keyCommand_select8", "MobileKeyCommandShowTab8");
  ExpectUMA(@"keyCommand_select9", "MobileKeyCommandShowLastTab");
  ExpectUMA(@"keyCommand_reportAnIssue", "MobileKeyCommandReportAnIssue");
  ExpectUMA(@"keyCommand_addToReadingList", "MobileKeyCommandAddToReadingList");
  ExpectUMA(@"keyCommand_showReadingList", "MobileKeyCommandShowReadingList");
  ExpectUMA(@"keyCommand_goToTabGrid", "MobileKeyCommandGoToTabGrid");
  ExpectUMA(@"keyCommand_clearBrowsingData",
            "MobileKeyCommandClearBrowsingData");
}

#pragma mark - Actions Tests

// Checks that KeyCommandsProvider implements the following actions.
TEST_F(KeyCommandsProviderTest, ImplementsActions) {
  [provider_ keyCommand_openNewTab];
  [provider_ keyCommand_openNewRegularTab];
  [provider_ keyCommand_openNewIncognitoTab];
  [provider_ keyCommand_openNewWindow];
  [provider_ keyCommand_openNewIncognitoWindow];
  [provider_ keyCommand_reopenLastClosedTab];
  [provider_ keyCommand_find];
  [provider_ keyCommand_findNext];
  [provider_ keyCommand_findPrevious];
  [provider_ keyCommand_openLocation];
  [provider_ keyCommand_closeTab];
  [provider_ keyCommand_showNextTab];
  [provider_ keyCommand_showPreviousTab];
  [provider_ keyCommand_showBookmarks];
  [provider_ keyCommand_addToBookmarks];
  [provider_ keyCommand_reload];
  [provider_ keyCommand_back];
  [provider_ keyCommand_forward];
  [provider_ keyCommand_showHistory];
  [provider_ keyCommand_voiceSearch];
  [provider_ keyCommand_showSettings];
  [provider_ keyCommand_stop];
  [provider_ keyCommand_showHelp];
  [provider_ keyCommand_showDownloads];
  [provider_ keyCommand_select1];
  [provider_ keyCommand_select2];
  [provider_ keyCommand_select3];
  [provider_ keyCommand_select4];
  [provider_ keyCommand_select5];
  [provider_ keyCommand_select6];
  [provider_ keyCommand_select7];
  [provider_ keyCommand_select8];
  [provider_ keyCommand_select9];
  [provider_ keyCommand_reportAnIssue];
  [provider_ keyCommand_addToReadingList];
  [provider_ keyCommand_showReadingList];
  [provider_ keyCommand_goToTabGrid];
  [provider_ keyCommand_clearBrowsingData];
}

// Checks the openNewTab logic based on a regular profile.
TEST_F(KeyCommandsProviderTest, OpenNewTab_RegularBrowserState) {
  id handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  provider_.sceneHandler = handler;
  id newTabCommand = [OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
    return command.shouldFocusOmnibox == YES && command.inIncognito == NO;
  }];
  OCMExpect([provider_.sceneHandler openURLInNewTab:newTabCommand]);

  [provider_ keyCommand_openNewTab];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Checks the openNewTab logic based on an incognito profile.
TEST_F(KeyCommandsProviderTest, OpenNewTab_IncognitoBrowserState) {
  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  browser_ = std::make_unique<TestBrowser>(incognito_profile);
  provider_ = [[KeyCommandsProvider alloc] initWithBrowser:browser_.get()];
  id handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  provider_.sceneHandler = handler;
  id newTabCommand = [OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
    return command.shouldFocusOmnibox == YES && command.inIncognito == YES;
  }];
  OCMExpect([provider_.sceneHandler openURLInNewTab:newTabCommand]);

  [provider_ keyCommand_openNewTab];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Checks that openNewRegularTab opens a tab in the regular profile.
TEST_F(KeyCommandsProviderTest, OpenNewRegularTab) {
  id handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  provider_.sceneHandler = handler;
  id newTabCommand = [OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
    return command.shouldFocusOmnibox == YES && command.inIncognito == NO;
  }];
  OCMExpect([provider_.sceneHandler openURLInNewTab:newTabCommand]);

  [provider_ keyCommand_openNewTab];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Checks that openNewIncognitoTab opens a tab in the Incognito profile.
TEST_F(KeyCommandsProviderTest, OpenNewIncognitoTab) {
  id handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  provider_.sceneHandler = handler;
  id newTabCommand = [OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
    return command.shouldFocusOmnibox == YES && command.inIncognito == YES;
  }];
  OCMExpect([provider_.sceneHandler openURLInNewTab:newTabCommand]);

  [provider_ keyCommand_openNewIncognitoTab];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Checks the next/previous tab actions work OK.
TEST_F(KeyCommandsProviderTest, NextPreviousTab) {
  InsertNewWebState(0);
  InsertNewWebState(1);
  InsertNewWebState(2);
  ASSERT_EQ(web_state_list()->count(), 3);

  [provider_ keyCommand_showNextTab];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_showNextTab];
  EXPECT_EQ(web_state_list()->active_index(), 1);
  [provider_ keyCommand_showNextTab];
  EXPECT_EQ(web_state_list()->active_index(), 2);
  [provider_ keyCommand_showNextTab];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_showPreviousTab];
  EXPECT_EQ(web_state_list()->active_index(), 2);
  [provider_ keyCommand_showPreviousTab];
  EXPECT_EQ(web_state_list()->active_index(), 1);
  [provider_ keyCommand_showPreviousTab];
  EXPECT_EQ(web_state_list()->active_index(), 0);
}

// Verifies that the Bookmarks are asked to be shown.
TEST_F(KeyCommandsProviderTest, ShowBookmarks) {
  id handler = OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
  provider_.browserCoordinatorHandler = handler;
  OCMExpect([provider_.browserCoordinatorHandler showBookmarksManager]);

  [provider_ keyCommand_showBookmarks];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Verifies that the downloads are asked to be shown.
TEST_F(KeyCommandsProviderTest, ShowDownloads) {
  id handler = OCMStrictProtocolMock(@protocol(DownloadListCommands));
  provider_.downloadListHandler = handler;
  OCMExpect([provider_.downloadListHandler showDownloadList]);

  [provider_ keyCommand_showDownloads];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Verifies that nothing is added to Bookmarks when there is no tab.
TEST_F(KeyCommandsProviderTest, AddToBookmarks_DoesntAddWhenNoTab) {
  provider_.bookmarksHandler =
      OCMStrictProtocolMock(@protocol(BookmarksCommands));

  [provider_ keyCommand_addToBookmarks];
}

// Verifies that nothing is added to Bookmarks when on the NTP.
TEST_F(KeyCommandsProviderTest, AddToBookmarks_DoesntAddWhenNTP) {
  provider_.bookmarksHandler =
      OCMStrictProtocolMock(@protocol(BookmarksCommands));
  InsertNewWebState(0);

  [provider_ keyCommand_addToBookmarks];
}

// Verifies that the correct URL is added to Bookmarks.
TEST_F(KeyCommandsProviderTest, AddToBookmarks_AddURL) {
  id handler = OCMStrictProtocolMock(@protocol(BookmarksCommands));
  provider_.bookmarksHandler = handler;
  GURL url = GURL("https://e.test");
  id addCommand = [OCMArg checkWithBlock:^BOOL(URLWithTitle* URL) {
    return URL.URL == url;
  }];
  OCMExpect([provider_.bookmarksHandler addOrEditBookmark:addCommand]);
  web::FakeWebState* web_state = InsertNewWebState(0);
  web_state->SetCurrentURL(url);

  [provider_ keyCommand_addToBookmarks];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Verifies that the Reading List is asked to be shown.
TEST_F(KeyCommandsProviderTest, ShowReadingList) {
  id handler = OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
  provider_.browserCoordinatorHandler = handler;
  OCMExpect([provider_.browserCoordinatorHandler showReadingList]);

  [provider_ keyCommand_showReadingList];

  EXPECT_OCMOCK_VERIFY(handler);
}

// Verifies that nothing is added to Reading List when there is no tab.
TEST_F(KeyCommandsProviderTest, AddToReadingList_DoesntAddWhenNoTab) {
  provider_.sceneHandler = OCMStrictProtocolMock(@protocol(SceneCommands));

  [provider_ keyCommand_addToReadingList];
}

// Verifies that nothing is added to Reading List when on the NTP.
TEST_F(KeyCommandsProviderTest, AddToReadingList_DoesntAddWhenNTP) {
  provider_.sceneHandler = OCMStrictProtocolMock(@protocol(SceneCommands));
  InsertNewWebState(0);

  [provider_ keyCommand_addToReadingList];
}

// Verifies that showing the tab at a given index is a no-op when there are no
// tabs.
TEST_F(KeyCommandsProviderTest, ShowTabAtIndex_NoTab) {
  ASSERT_EQ(web_state_list()->count(), 0);

  [provider_ keyCommand_select1];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select2];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select3];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select4];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select5];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select6];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select7];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select8];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
  [provider_ keyCommand_select9];
  EXPECT_EQ(web_state_list()->active_index(), WebStateList::kInvalidIndex);
}

// Verifies that showing the tab at a given index is a no-op when there is one
// tab.
TEST_F(KeyCommandsProviderTest, ShowTabAtIndex_OneTab) {
  InsertNewWebState(0);
  ASSERT_EQ(web_state_list()->count(), 1);

  [provider_ keyCommand_select1];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select2];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select3];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select4];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select5];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select6];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select7];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select8];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select9];
  EXPECT_EQ(web_state_list()->active_index(), 0);
}

// Verifies that showing the tab at a given index is showing the correct tab.
TEST_F(KeyCommandsProviderTest, ShowTabAtIndex_SomeTabs) {
  InsertNewWebState(0);
  InsertNewWebState(1);
  InsertNewWebState(2);
  InsertNewWebState(3);
  InsertNewWebState(4);
  InsertNewWebState(5);
  InsertNewWebState(6);
  InsertNewWebState(7);
  InsertNewWebState(8);
  InsertNewWebState(9);
  InsertNewWebState(10);
  ASSERT_EQ(web_state_list()->count(), 11);

  [provider_ keyCommand_select1];
  EXPECT_EQ(web_state_list()->active_index(), 0);
  [provider_ keyCommand_select2];
  EXPECT_EQ(web_state_list()->active_index(), 1);
  [provider_ keyCommand_select3];
  EXPECT_EQ(web_state_list()->active_index(), 2);
  [provider_ keyCommand_select4];
  EXPECT_EQ(web_state_list()->active_index(), 3);
  [provider_ keyCommand_select5];
  EXPECT_EQ(web_state_list()->active_index(), 4);
  [provider_ keyCommand_select6];
  EXPECT_EQ(web_state_list()->active_index(), 5);
  [provider_ keyCommand_select7];
  EXPECT_EQ(web_state_list()->active_index(), 6);
  [provider_ keyCommand_select8];
  EXPECT_EQ(web_state_list()->active_index(), 7);
  [provider_ keyCommand_select9];
  EXPECT_EQ(web_state_list()->active_index(), 10);
}

// Verifies that KeyCommandsProvider performs the correct back/forward
// navigation actions.
TEST_F(KeyCommandsProviderTest, BackForward) {
  web::FakeWebState* web_state = InsertNewWebPageWithMultipleEntries(0);
  web::NavigationManager* navigation_manager =
      web_state->GetNavigationManager();
  int initial_index = navigation_manager->GetLastCommittedItemIndex();

  if (IsLensOverlaySameTabNavigationEnabled(profile_->GetPrefs())) {
    OCMExpect([mock_page_side_swipe_commands_handler_
        navigateBackWithSideSwipeAnimationIfNeeded]);
  }

  [provider_ keyCommand_back];
  EXPECT_EQ(navigation_manager->GetLastCommittedItemIndex(), initial_index - 1);

  if (IsLensOverlaySameTabNavigationEnabled(profile_->GetPrefs())) {
    OCMExpect([mock_page_side_swipe_commands_handler_
        navigateBackWithSideSwipeAnimationIfNeeded]);
  }

  [provider_ keyCommand_back];
  EXPECT_EQ(navigation_manager->GetLastCommittedItemIndex(), initial_index - 2);

  [provider_ keyCommand_forward];
  EXPECT_EQ(navigation_manager->GetLastCommittedItemIndex(), initial_index - 1);

  [provider_ keyCommand_forward];
  EXPECT_EQ(navigation_manager->GetLastCommittedItemIndex(), initial_index);

  if (IsLensOverlaySameTabNavigationEnabled(profile_->GetPrefs())) {
    EXPECT_OCMOCK_VERIFY(mock_page_side_swipe_commands_handler_);
  }
}

#pragma mark - Validate

TEST_F(KeyCommandsProviderTest, ValidateCommands) {
  // Open a tab.
  web::FakeWebState* web_state = InsertNewWebState(0);
  NewTabPageTabHelper::CreateForWebState(web_state);
  FindTabHelper::CreateForWebState(web_state);

  EXPECT_TRUE(CanPerform(@"keyCommand_find"));
  EXPECT_TRUE(CanPerform(@"keyCommand_select1"));

  for (UIKeyCommand* command in provider_.keyCommands) {
    [provider_ validateCommand:command];
    if (command.action == @selector(keyCommand_find)) {
      EXPECT_NSEQ(
          command.discoverabilityTitle,
          l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_FIND_IN_PAGE));
    }
    if (command.action == @selector(keyCommand_select1)) {
      EXPECT_NSEQ(command.discoverabilityTitle,
                  l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_FIRST_TAB));
    }
  }
}

TEST_F(KeyCommandsProviderTest, ValidateBookmarkCommand) {
  // Open a tab with a URL.
  GURL url = GURL("https://test/url");
  auto web_state = CreateFakeWebStateWithURL(url);
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  for (UIKeyCommand* command in provider_.keyCommands) {
    [provider_ validateCommand:command];
    if (command.action == @selector(keyCommand_addToBookmarks)) {
      EXPECT_NSEQ(
          command.discoverabilityTitle,
          l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_ADD_TO_BOOKMARKS));
    }
  }

  // Bookmark the page.
  const bookmarks::BookmarkNode* bookmark_bar =
      bookmark_model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* bookmark =
      bookmark_model_->AddURL(bookmark_bar, 0, u"", url);

  for (UIKeyCommand* command in provider_.keyCommands) {
    [provider_ validateCommand:command];
    if (command.action == @selector(keyCommand_addToBookmarks)) {
      EXPECT_NSEQ(
          command.discoverabilityTitle,
          l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_EDIT_BOOKMARK));
    }
  }

  // Remove the bookmark.
  bookmark_model_->Remove(
      bookmark, bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);

  for (UIKeyCommand* command in provider_.keyCommands) {
    [provider_ validateCommand:command];
    if (command.action == @selector(keyCommand_addToBookmarks)) {
      EXPECT_NSEQ(
          command.discoverabilityTitle,
          l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_ADD_TO_BOOKMARKS));
    }
  }
}

// Checks that clearing the Browser doesn't lead to a crash.
TEST_F(KeyCommandsProviderTest, ClearingBrowserDoesntCrash) {
  InsertNewWebState(0);
  EXPECT_TRUE(CanPerform(@"keyCommand_showNextTab"));

  browser_.reset();

  EXPECT_FALSE(CanPerform(@"keyCommand_showNextTab"));
}

// Checks that some commands are not available in ReadingMode.
TEST_F(KeyCommandsProviderTest, TestReadingMode) {
  // Open a tab with a URL.
  GURL url = GURL("https://test/url");
  auto web_state_unique = CreateFakeWebStateWithURL(url);
  auto web_state = web_state_unique.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state_unique),
      WebStateList::InsertionParams::Automatic().Activate());
  web_state->SetWebFramesManager(web::ContentWorld::kIsolatedWorld,
                                 std::make_unique<web::FakeWebFramesManager>());

  ReaderModeTabHelper::CreateForWebState(
      web_state, DistillerServiceFactory::GetForProfile(profile_.get()));
  SnapshotSourceTabHelper::CreateForWebState(web_state);
  ReaderModeTabHelper* tab_helper =
      ReaderModeTabHelper::FromWebState(web_state);
  EXPECT_TRUE(CanPerform(@"keyCommand_addToReadingList"));
  EXPECT_TRUE(CanPerform(@"keyCommand_addToBookmarks"));

  tab_helper->ActivateReader(ReaderModeAccessPoint::kAIHub);
  EXPECT_FALSE(CanPerform(@"keyCommand_addToReadingList"));
  EXPECT_FALSE(CanPerform(@"keyCommand_addToBookmarks"));
}

// Tests that reload and stop key commands are disabled while the active tab is
// `kActorControlled`, and re-enabled in `kUserControlled` and `kInactive`.
TEST_F(KeyCommandsProviderTest, CanPerform_ReloadAndStopDuringActuation) {
  web::FakeWebState* web_state = InsertNewWebState(0);
  ActorTabHelper::CreateForWebState(web_state);
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state);
  ASSERT_NE(nullptr, actor_tab_helper);

  EXPECT_TRUE(CanPerform(@"keyCommand_reload"));
  EXPECT_TRUE(CanPerform(@"keyCommand_stop"));

  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  EXPECT_FALSE(CanPerform(@"keyCommand_reload"));
  EXPECT_FALSE(CanPerform(@"keyCommand_stop"));

  actor_tab_helper->SetControlState(actor::ActorControlState::kUserControlled);
  EXPECT_TRUE(CanPerform(@"keyCommand_reload"));
  EXPECT_TRUE(CanPerform(@"keyCommand_stop"));

  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  EXPECT_FALSE(CanPerform(@"keyCommand_reload"));
  EXPECT_FALSE(CanPerform(@"keyCommand_stop"));

  actor_tab_helper->SetControlState(actor::ActorControlState::kInactive);
  EXPECT_TRUE(CanPerform(@"keyCommand_reload"));
  EXPECT_TRUE(CanPerform(@"keyCommand_stop"));
}

// Tests that an Incognito `KeyCommandsProvider` blocks all commands and does
// not mutate command titles when Incognito content requires authentication,
// while a regular `KeyCommandsProvider` in the same scene remains unaffected.
TEST_F(KeyCommandsProviderTest, LockedIncognitoBrowserBlocksCommands) {
  GURL url("https://test/url");
  auto regular_web_state = CreateFakeWebStateWithURL(url);
  browser_->GetWebStateList()->InsertWebState(
      std::move(regular_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  TestBrowser otr_browser(incognito_profile, scene_state_);
  WebNavigationBrowserAgent::CreateForBrowser(&otr_browser);
  KeyCommandsProvider* otr_provider =
      [[KeyCommandsProvider alloc] initWithBrowser:&otr_browser];

  auto otr_web_state_1 = CreateFakeWebStateWithURL(url);
  otr_web_state_1->SetBrowserState(incognito_profile);
  web::FakeWebState* active_otr_web_state = otr_web_state_1.get();
  NewTabPageTabHelper::CreateForWebState(active_otr_web_state);
  FindTabHelper::CreateForWebState(active_otr_web_state);
  otr_browser.GetWebStateList()->InsertWebState(
      std::move(otr_web_state_1),
      WebStateList::InsertionParams::Automatic().Activate());
  auto otr_web_state_2 = CreateFakeWebStateWithURL(GURL("https://test/url2"));
  otr_web_state_2->SetBrowserState(incognito_profile);
  otr_browser.GetWebStateList()->InsertWebState(
      std::move(otr_web_state_2), WebStateList::InsertionParams::AtIndex(1));

  const bookmarks::BookmarkNode* bookmark_bar =
      bookmark_model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* bookmark =
      bookmark_model_->AddURL(bookmark_bar, 0, u"", url);

  NSArray<NSString*>* actions = @[
    @"keyCommand_openNewTab",
    @"keyCommand_openNewRegularTab",
    @"keyCommand_openNewIncognitoTab",
    @"keyCommand_openLocation",
    @"keyCommand_closeTab",
    @"keyCommand_showNextTab",
    @"keyCommand_showPreviousTab",
    @"keyCommand_select1",
    @"keyCommand_showBookmarks",
    @"keyCommand_addToBookmarks",
    @"keyCommand_addToReadingList",
    @"keyCommand_showReadingList",
    @"keyCommand_find",
    @"keyCommand_reload",
    @"keyCommand_goToTabGrid",
    @"keyCommand_showSettings",
  ];

  UIKeyCommand* expected_command = UIKeyCommand.cr_addToBookmarks;

  // Verify locking via biometric reauth and soft lock both block OTR commands.
  for (IncognitoLockState lock_state :
       {IncognitoLockState::kReauth, IncognitoLockState::kSoftLock}) {
    scene_state_.incognitoState.lockState = lock_state;

    for (NSString* action in actions) {
      EXPECT_FALSE([otr_provider canPerformAction:NSSelectorFromString(action)
                                       withSender:nil]);
    }

    UIKeyCommand* add_bookmark_command = UIKeyCommand.cr_addToBookmarks;
    [otr_provider validateCommand:add_bookmark_command];
    EXPECT_NSEQ(add_bookmark_command.title, expected_command.title);
    EXPECT_NSEQ(add_bookmark_command.discoverabilityTitle,
                expected_command.discoverabilityTitle);
    EXPECT_NSEQ(add_bookmark_command.image, expected_command.image);

    // Regular browser commands in the same scene stay enabled.
    EXPECT_TRUE(CanPerform(@"keyCommand_openNewTab"));
    EXPECT_TRUE(CanPerform(@"keyCommand_openNewRegularTab"));
    EXPECT_TRUE(CanPerform(@"keyCommand_addToBookmarks"));
  }

  // Unlocking restores OTR commands and command validation.
  scene_state_.incognitoState.lockState = IncognitoLockState::kNone;
  for (NSString* action in actions) {
    EXPECT_TRUE([otr_provider canPerformAction:NSSelectorFromString(action)
                                    withSender:nil]);
  }
  UIKeyCommand* add_bookmark_command = UIKeyCommand.cr_addToBookmarks;
  EXPECT_NSEQ(add_bookmark_command.discoverabilityTitle,
              expected_command.discoverabilityTitle);
  [otr_provider validateCommand:add_bookmark_command];
  EXPECT_NSEQ(add_bookmark_command.discoverabilityTitle,
              l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_EDIT_BOOKMARK));

  bookmark_model_->Remove(
      bookmark, bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);
}
