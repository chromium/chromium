// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/browser/bookmark_node.h"
#import "components/send_tab_to_self/features.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_ios_unit_test_support.h"
#import "ios/chrome/browser/bookmarks/ui_bundled/bookmark_mutator.h"
#import "ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_home_view_controller.h"
#import "ios/chrome/browser/reminder_notifications/coordinator/reminder_notifications_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/url_constants.h"

namespace {

NSString* const kTestCopyURLString = @"https://example.com/";

// FakeWebState subclass that records user JavaScript execution.
class RecordingFakeWebState : public web::FakeWebState {
 public:
  void ExecuteUserJavaScript(NSString* javaScript) override {
    executed_javascript_ = [javaScript copy];
  }

  NSString* executed_javascript() const { return executed_javascript_; }

 private:
  NSString* executed_javascript_ = nil;
};

}  // namespace

// Test fixture for BookmarksCoordinator.
class BookmarksCoordinatorTest : public BookmarkIOSUnitTestSupport {
 protected:
  BookmarksCoordinatorTest() {
    // The "Set a reminder" UI is only available with this feature.
    feature_list_.InitAndEnableFeature(send_tab_to_self::kIOSTabReminders);
  }

  void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) override {
    builder.AddTestingFactory(PasteboardServiceFactory::GetInstance(),
                              fake_pasteboard_.GetTestingFactory());
  }

  void SetUp() override {
    BookmarkIOSUnitTestSupport::SetUp();

    bookmark_ = AddBookmark(bookmark_model_->mobile_node(), u"foo");

    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];

    // Set up SceneCommands mock. Because SceneCommands conforms to
    // SettingsCommands, that needs to be mocked and dispatched as well.
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));

    // Make BookmarksCoordinator create `mock_reminder_coordinator_` instead of
    // a real ReminderNotificationsCoordinator, to observe when it is started
    // and stopped.
    mock_reminder_coordinator_class_ =
        OCMClassMock([ReminderNotificationsCoordinator class]);
    mock_reminder_coordinator_ = mock_reminder_coordinator_class_;
    OCMStub([mock_reminder_coordinator_class_ alloc])
        .andReturn(mock_reminder_coordinator_class_);
    OCMStub([mock_reminder_coordinator_
                initWithBaseViewController:[OCMArg any]
                                   browser:browser_.get()])
        .andReturn(mock_reminder_coordinator_class_);

    coordinator_ = CreateCoordinatorForBrowser(browser_.get());
  }

  void TearDown() override {
    // Coordinators must be stopped before their browsers are destroyed.
    [otr_coordinator_ stop];
    otr_coordinator_ = nil;
    otr_browser_.reset();
    [coordinator_ stop];
    coordinator_ = nil;
    [mock_reminder_coordinator_class_ stopMocking];
    bookmark_ = nullptr;
    BookmarkIOSUnitTestSupport::TearDown();
  }

  // Asks `coordinator_` to show the "Set a reminder" UI for `node`, as the
  // bookmark browser does when the user picks "Set a reminder" in the context
  // menu of a bookmark.
  void ShowSetTabReminderUI(const bookmarks::BookmarkNode* node) {
    [static_cast<id<BookmarksHomeViewControllerDelegate>>(coordinator_)
                bookmarkHomeViewController:nil
        wantsToShowSetTabReminderUIForNode:node];
  }

  // Presents the bookmark browser, asks `coordinator_` to show the "Set a
  // reminder" UI for `bookmark_` and checks that the UI is started.
  void PresentBookmarksAndShowReminderUI() {
    [coordinator_ presentBookmarks];
    OCMExpect([mock_reminder_coordinator_ start]);
    ShowSetTabReminderUI(bookmark_);
    EXPECT_OCMOCK_VERIFY(mock_reminder_coordinator_class_);
  }

  // Inserts a RecordingFakeWebState with `url` and a main frame with `origin`
  // (if set), optionally activating it. Returns the inserted WebState.
  RecordingFakeWebState* AddWebState(const GURL& url,
                                     std::optional<url::Origin> origin,
                                     bool activate = true) {
    auto web_state = std::make_unique<RecordingFakeWebState>();
    web_state->SetBrowserState(profile_);
    web_state->SetCurrentURL(url);
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    if (origin) {
      frames_manager->AddWebFrame(
          web::FakeWebFrame::CreateMainWebFrame(*origin));
    }
    web_state->SetWebFramesManager(web::ContentWorld::kPageContentWorld,
                                   std::move(frames_manager));
    RecordingFakeWebState* raw_web_state = web_state.get();
    WebStateList::InsertionParams params =
        WebStateList::InsertionParams::AtIndex(
            browser_->GetWebStateList()->count());
    if (activate) {
      params = params.Activate();
    }
    browser_->GetWebStateList()->InsertWebState(std::move(web_state), params);
    return raw_web_state;
  }

  // Presents the bookmark browser and waits for the presentation transition to
  // finish.
  void PresentBookmarksAndWait() {
    [coordinator_ presentBookmarks];
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^{
          return base_view_controller_.presentedViewController != nil &&
                 !base_view_controller_.presentedViewController
                      .isBeingPresented;
        }));
  }

  // Dismisses the bookmark browser with `url` and waits until the bookmark
  // open action runs in the dismissal completion block.
  void DismissWithURLAndWait(const GURL& url) {
    base::UserActionTester user_action_tester;
    base::UserActionTester* tester_ptr = &user_action_tester;
    [static_cast<id<BookmarksHomeViewControllerDelegate>>(coordinator_)
        bookmarkHomeViewControllerWantsDismissal:nil
                                navigationToUrls:{url}
                                     inIncognito:NO
                                          newTab:NO];
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^{
          return tester_ptr->GetActionCount(
                     "MobileBookmarkManagerEntryOpened") == 1;
        }));
  }

  // Attaches required agents and command handlers to `browser` and returns a
  // configured `BookmarksCoordinator`.
  BookmarksCoordinator* CreateCoordinatorForBrowser(Browser* browser) {
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser);
    UrlLoadingBrowserAgent::CreateForBrowser(browser);
    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_snackbar_handler_
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_settings_handler_
                             forProtocol:@protocol(SettingsCommands)];

    BookmarksCoordinator* coordinator =
        [[BookmarksCoordinator alloc] initWithBrowser:browser];
    coordinator.baseViewController = base_view_controller_;
    return coordinator;
  }

  // Creates an off-the-record `BookmarksCoordinator` with required agents and
  // command handlers registered, and presents it.
  void PresentIncognitoBookmarksCoordinator() {
    TestProfileIOS* otr_profile =
        profile_->CreateOffTheRecordProfileWithTestingFactories(
            {TestProfileIOS::TestingFactory{
                PasteboardServiceFactory::GetInstance(),
                fake_pasteboard_.GetTestingFactory()}});
    otr_browser_.emplace(otr_profile);
    otr_coordinator_ = CreateCoordinatorForBrowser(&*otr_browser_);
    [otr_coordinator_ presentBookmarks];
  }

  // Returns the top `BookmarksHomeViewController` from the presented
  // navigation controller.
  BookmarksHomeViewController* PresentedBookmarksHomeViewController() {
    UINavigationController* navigation_controller =
        base::apple::ObjCCast<UINavigationController>(
            base_view_controller_.presentedViewController);
    return base::apple::ObjCCast<BookmarksHomeViewController>(
        navigation_controller.topViewController);
  }

  base::test::ScopedFeatureList feature_list_;
  ScopedKeyWindow scoped_key_window_;
  FakePasteboard fake_pasteboard_;
  UIViewController* base_view_controller_;
  id mock_snackbar_handler_;
  id mock_scene_handler_;
  id mock_settings_handler_;
  // Class mock of ReminderNotificationsCoordinator, and the same object typed
  // as an instance of the mocked class.
  id mock_reminder_coordinator_class_;
  ReminderNotificationsCoordinator* mock_reminder_coordinator_;
  // Bookmark the "Set a reminder" UI is shown for.
  raw_ptr<const bookmarks::BookmarkNode> bookmark_ = nullptr;
  BookmarksCoordinator* coordinator_;
  std::optional<TestBrowser> otr_browser_;
  BookmarksCoordinator* otr_coordinator_ = nil;
};

// Tests that the "Set a reminder" UI is stopped when the bookmark browser is
// dismissed programmatically while it is shown, and that it can be shown again
// the next time the bookmark browser is presented (crbug.com/446105496).
TEST_F(BookmarksCoordinatorTest, StopsReminderUIWhenBookmarksAreDismissed) {
  PresentBookmarksAndShowReminderUI();

  // The "Set a reminder" UI is not dismissed by the user here: the bookmark
  // browser it is presented on is dismissed by its owner.
  OCMExpect([mock_reminder_coordinator_ stop]);
  [coordinator_ dismissBookmarkModalControllerAnimated:NO];
  EXPECT_OCMOCK_VERIFY(mock_reminder_coordinator_class_);

  PresentBookmarksAndShowReminderUI();
}

// Tests that the "Set a reminder" UI is stopped when the coordinator is
// stopped while it is shown.
TEST_F(BookmarksCoordinatorTest, StopsReminderUIWhenStopped) {
  PresentBookmarksAndShowReminderUI();

  OCMExpect([mock_reminder_coordinator_ stop]);
  [coordinator_ stop];
  EXPECT_OCMOCK_VERIFY(mock_reminder_coordinator_class_);
}

// Tests that asking for the "Set a reminder" UI while it is already shown
// stops the previous one instead of crashing.
TEST_F(BookmarksCoordinatorTest, StopsPreviousReminderUIWhenShownAgain) {
  PresentBookmarksAndShowReminderUI();

  OCMExpect([mock_reminder_coordinator_ stop]);
  OCMExpect([mock_reminder_coordinator_ start]);
  ShowSetTabReminderUI(bookmark_);
  EXPECT_OCMOCK_VERIFY(mock_reminder_coordinator_class_);
}

// Tests that a `javascript:` bookmark runs when the active tab is still on the
// initial page.
TEST_F(BookmarksCoordinatorTest, RunsBookmarkletOnUnchangedPage) {
  const GURL url("https://example.com/page");
  RecordingFakeWebState* web_state = AddWebState(url, url::Origin::Create(url));

  PresentBookmarksAndWait();
  DismissWithURLAndWait(GURL("javascript:void(0)"));

  EXPECT_NSEQ(@"void(0)", web_state->executed_javascript());
}

// Tests that a `javascript:` bookmark runs on an unchanged page with an opaque
// origin.
TEST_F(BookmarksCoordinatorTest, RunsBookmarkletOnUnchangedOpaqueOriginPage) {
  const GURL url(url::kAboutBlankURL);
  RecordingFakeWebState* web_state = AddWebState(url, url::Origin());

  PresentBookmarksAndWait();
  DismissWithURLAndWait(GURL("javascript:void(0)"));

  EXPECT_NSEQ(@"void(0)", web_state->executed_javascript());
}

// Tests that a `javascript:` bookmark doesn't run if the active tab switched
// to another tab with the same URL and origin while bookmarks were open.
TEST_F(BookmarksCoordinatorTest, BlocksBookmarkletWhenActiveTabSwitches) {
  const GURL url("https://example.com/page");
  const url::Origin origin = url::Origin::Create(url);
  RecordingFakeWebState* first_tab =
      AddWebState(url, origin, /*activate=*/true);
  RecordingFakeWebState* second_tab =
      AddWebState(url, origin, /*activate=*/false);

  PresentBookmarksAndWait();
  browser_->GetWebStateList()->ActivateWebStateAt(1);
  DismissWithURLAndWait(GURL("javascript:void(0)"));

  EXPECT_NSEQ(nil, first_tab->executed_javascript());
  EXPECT_NSEQ(nil, second_tab->executed_javascript());
}

// Tests that a `javascript:` bookmark doesn't run if a navigation is pending
// even when the visible URL is still the initial URL.
TEST_F(BookmarksCoordinatorTest, BlocksBookmarkletWhenNavigationPending) {
  const GURL url("https://example.com/page");
  RecordingFakeWebState* web_state = AddWebState(url, url::Origin::Create(url));

  PresentBookmarksAndWait();
  std::unique_ptr<web::NavigationItem> pending_item =
      web::NavigationItem::Create();
  pending_item->SetURL(GURL("https://other.example/"));
  static_cast<web::FakeNavigationManager*>(web_state->GetNavigationManager())
      ->SetPendingItem(pending_item.get());
  DismissWithURLAndWait(GURL("javascript:void(0)"));

  EXPECT_NSEQ(nil, web_state->executed_javascript());
}

// Tests that a `javascript:` bookmark doesn't run if the main frame origin
// changed while the URL stayed the same.
TEST_F(BookmarksCoordinatorTest, BlocksBookmarkletWhenOriginChanges) {
  const GURL url(url::kAboutBlankURL);
  RecordingFakeWebState* web_state = AddWebState(url, url::Origin());

  PresentBookmarksAndWait();
  auto* frames_manager = static_cast<web::FakeWebFramesManager*>(
      web_state->GetPageWorldWebFramesManager());
  frames_manager->RemoveWebFrame(web::kMainFakeFrameId);
  frames_manager->AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(url::Origin()));
  DismissWithURLAndWait(GURL("javascript:void(0)"));

  EXPECT_NSEQ(nil, web_state->executed_javascript());
}

// Tests that a `javascript:` bookmark doesn't run if the active tab had no
// main frame when bookmarks were presented, even if one registers later. This
// is an accepted limitation of `JavaScriptURLTarget` (failing closed rather
// than observing frame registration), not a desired specification.
TEST_F(BookmarksCoordinatorTest, BlocksBookmarkletWhenNoMainFrameOnPresent) {
  const GURL url("https://example.com/page");
  RecordingFakeWebState* web_state = AddWebState(url, std::nullopt);

  PresentBookmarksAndWait();
  auto* frames_manager = static_cast<web::FakeWebFramesManager*>(
      web_state->GetPageWorldWebFramesManager());
  frames_manager->AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(url)));
  DismissWithURLAndWait(GURL("javascript:void(0)"));

  EXPECT_NSEQ(nil, web_state->executed_javascript());
}

// Tests that the presented `BookmarksHomeViewController.mutator` writes to the
// regular `PasteboardService` when initialized with a regular browser.
TEST_F(BookmarksCoordinatorTest, CopyURLStringUsesRegularPasteboardService) {
  [coordinator_ presentBookmarks];
  BookmarksHomeViewController* home_view_controller =
      PresentedBookmarksHomeViewController();
  ASSERT_TRUE(home_view_controller);
  id<BookmarkMutator> mutator = home_view_controller.mutator;
  ASSERT_TRUE(mutator);

  [mutator copyURLString:kTestCopyURLString];

  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_FALSE(*fake_pasteboard_.last_is_off_the_record());
  EXPECT_NSEQ(kTestCopyURLString, fake_pasteboard_.StoredText());
}

// Tests that the presented `BookmarksHomeViewController.mutator` writes to the
// off-the-record `PasteboardService` when initialized with an incognito
// browser.
TEST_F(BookmarksCoordinatorTest, CopyURLStringUsesIncognitoPasteboardService) {
  PresentIncognitoBookmarksCoordinator();
  BookmarksHomeViewController* home_view_controller =
      PresentedBookmarksHomeViewController();
  ASSERT_TRUE(home_view_controller);
  id<BookmarkMutator> mutator = home_view_controller.mutator;
  ASSERT_TRUE(mutator);

  [mutator copyURLString:kTestCopyURLString];

  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_TRUE(*fake_pasteboard_.last_is_off_the_record());
  EXPECT_NSEQ(kTestCopyURLString, fake_pasteboard_.StoredText());
}

// Tests that stopping the coordinator clears `mutator` and ignores copies.
TEST_F(BookmarksCoordinatorTest, CopyURLStringIgnoredAfterStop) {
  PresentIncognitoBookmarksCoordinator();
  BookmarksHomeViewController* home_view_controller =
      PresentedBookmarksHomeViewController();
  ASSERT_TRUE(home_view_controller);
  id<BookmarkMutator> mutator = home_view_controller.mutator;
  ASSERT_TRUE(mutator);

  [otr_coordinator_ stop];
  otr_coordinator_ = nil;
  EXPECT_EQ(nil, home_view_controller.mutator);
  [mutator copyURLString:kTestCopyURLString];

  EXPECT_FALSE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}
