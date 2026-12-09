// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_coordinator.h"

#import <UIKit/UIKit.h>

#import <deque>
#import <memory>
#import <string>
#import <string_view>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/run_loop.h"
#import "base/values.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_ios_unit_test_support.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/send_tab_to_self_commands.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_presentation.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/canonical_url_retriever.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_file_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_url_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_scenario.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kPage1URL[] = "https://page1.example/";
constexpr char kCanonicalPage1URL[] = "https://canonical.page1.example/";
constexpr char16_t kPage1Title[] = u"Page 1";
constexpr char kMimeTypePDF[] = "application/pdf";

}  // namespace

class ActivityServiceCoordinatorTest : public BookmarkIOSUnitTestSupport {
 protected:
  void SetUp() override {
    BookmarkIOSUnitTestSupport::SetUp();

    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    base_view_controller_ = [[UIViewController alloc] init];
    base_view_controller_mock_ = OCMPartialMock(base_view_controller_);
    source_view_ = [[UIView alloc] init];

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    id<BrowserCoordinatorCommands> mock_browser_coordinator_handler =
        OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
    id<FindInPageCommands> mock_find_in_page_handler =
        OCMStrictProtocolMock(@protocol(FindInPageCommands));
    id<SendTabToSelfCommands> mock_send_tab_to_self_handler =
        OCMStrictProtocolMock(@protocol(SendTabToSelfCommands));
    id<BookmarksCommands> mock_bookmarks_handler =
        OCMStrictProtocolMock(@protocol(BookmarksCommands));
    id<HelpCommands> mock_help_handler =
        OCMStrictProtocolMock(@protocol(HelpCommands));
    command_handler_mocks_ = @[
      mock_browser_coordinator_handler, mock_find_in_page_handler,
      mock_send_tab_to_self_handler, mock_bookmarks_handler, mock_help_handler
    ];
    [dispatcher startDispatchingToTarget:mock_browser_coordinator_handler
                             forProtocol:@protocol(BrowserCoordinatorCommands)];
    [dispatcher startDispatchingToTarget:mock_find_in_page_handler
                             forProtocol:@protocol(FindInPageCommands)];
    [dispatcher startDispatchingToTarget:mock_send_tab_to_self_handler
                             forProtocol:@protocol(SendTabToSelfCommands)];
    [dispatcher startDispatchingToTarget:mock_bookmarks_handler
                             forProtocol:@protocol(BookmarksCommands)];
    [dispatcher startDispatchingToTarget:mock_help_handler
                             forProtocol:@protocol(HelpCommands)];

    activity_view_controller_mock_ =
        OCMClassMock([UIActivityViewController class]);
    OCMStub([activity_view_controller_mock_ alloc])
        .andReturn(activity_view_controller_mock_);
  }

  void TearDown() override {
    // Verify and stop mocking `base_view_controller_` before stopping
    // `coordinator_` so teardown dismissal does not collide with test-specific
    // `OCMReject` or `OCMExpect` matchers.
    EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
    [base_view_controller_mock_ stopMocking];
    base_view_controller_mock_ = nil;
    [coordinator_ stop];
    coordinator_ = nil;
    EXPECT_OCMOCK_VERIFY(activity_view_controller_mock_);
    [activity_view_controller_mock_ stopMocking];
    activity_view_controller_mock_ = nil;
    command_handler_mocks_ = nil;
    BookmarkIOSUnitTestSupport::TearDown();
  }

  // Creates and activates a `FakeWebState` configured with an HTTPS URL and a
  // `FakeWebFrame` that asynchronously resolves the canonical URL script.
  web::FakeWebState* AppendWebState(const GURL& url,
                                    const std::u16string& title,
                                    std::string_view canonical_url,
                                    id activity_item) {
    base::Value& canonical_url_value =
        canonical_url_values_.emplace_back(canonical_url);

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetCurrentURL(url);
    web_state->SetTitle(title);
    web_state->SetActivityItem(activity_item);
    SnapshotTabHelper::CreateForWebState(web_state.get());
    SnapshotSourceTabHelper::CreateForWebState(web_state.get());

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto main_frame =
        web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(url));
    main_frame->AddResultForExecutedJs(&canonical_url_value,
                                       activity_services::kCanonicalURLScript);
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state->SetWebFramesManager(std::move(frames_manager));

    web::FakeWebState* web_state_ptr = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return web_state_ptr;
  }

  // Creates a coordinator using default `SharingParams` when `params` is `nil`.
  ActivityServiceCoordinator* CreateCoordinator(SharingParams* params = nil) {
    SharingParams* sharing_params =
        params
            ?: [[SharingParams alloc]
                   initWithScenario:SharingScenario::TabShareButton];
    [coordinator_ stop];
    coordinator_ = [[ActivityServiceCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                            params:sharing_params
                        sourceView:source_view_
                        sourceRect:CGRectZero];
    return coordinator_;
  }

  // Expects `UIActivityViewController` creation and presentation, optionally
  // populating `captured_items` with the passed activity items and quitting
  // `run_loop` once presented.
  void ExpectPresentation(base::RunLoop* run_loop,
                          NSMutableArray* captured_items = nil) {
    OCMExpect(
        [activity_view_controller_mock_
            initWithActivityItems:[OCMArg checkWithBlock:^BOOL(NSArray* items) {
              [captured_items setArray:items];
              return YES;
            }]
            applicationActivities:[OCMArg any]])
        .andReturn(activity_view_controller_mock_);

    auto quit_closure = run_loop->QuitClosure();
    OCMExpect([base_view_controller_mock_
                  presentViewController:activity_view_controller_mock_
                               animated:YES
                             completion:nil])
        .andDo(^(NSInvocation*) {
          quit_closure.Run();
        });
  }

  UIViewController* base_view_controller_;
  id base_view_controller_mock_;
  UIView* source_view_;
  id activity_view_controller_mock_;
  // Retained because `CommandDispatcher` holds forwarding targets weakly.
  NSArray* command_handler_mocks_;
  ActivityServiceCoordinator* coordinator_;
  // `FakeWebFrame::AddResultForExecutedJs` stores raw pointers to these values,
  // so they must outlive `browser_` (which
  // `BookmarkIOSUnitTestSupport::TearDown` resets before derived fixture
  // members are destroyed). `std::deque` keeps element addresses stable across
  // multiple `AppendWebState` calls.
  std::deque<base::Value> canonical_url_values_;
  base::ScopedTempDir temp_dir_;
};

// Tests that sharing the current page includes the `WebState`'s activity item
// when the visible URL has not changed during canonical URL retrieval.
TEST_F(ActivityServiceCoordinatorTest,
       ShareCurrentPage_IncludesActivityItemWhenURLUnchanged) {
  NSObject* page1_activity_item = [[NSObject alloc] init];
  AppendWebState(GURL(kPage1URL), kPage1Title, kCanonicalPage1URL,
                 page1_activity_item);

  base::RunLoop run_loop;
  NSMutableArray* captured_items = [NSMutableArray array];
  ExpectPresentation(&run_loop, captured_items);

  ActivityServiceCoordinator* coordinator = CreateCoordinator();
  [coordinator start];

  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(activity_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  ASSERT_EQ(2U, captured_items.count);
  ChromeActivityURLSource* url_source =
      base::apple::ObjCCast<ChromeActivityURLSource>(captured_items[0]);
  EXPECT_TRUE(url_source);
  EXPECT_EQ(page1_activity_item, captured_items[1]);
}

// Tests that sharing a file includes the `WebState`'s activity item when the
// visible URL has not changed during canonical URL retrieval.
TEST_F(ActivityServiceCoordinatorTest,
       ShareFile_IncludesActivityItemWhenURLUnchanged) {
  NSObject* page1_activity_item = [[NSObject alloc] init];
  web::FakeWebState* web_state = AppendWebState(
      GURL(kPage1URL), kPage1Title, kCanonicalPage1URL, page1_activity_item);
  web_state->SetContentsMimeType(kMimeTypePDF);

  base::FilePath file_path = temp_dir_.GetPath().Append("document.pdf");
  ASSERT_TRUE(base::WriteFile(file_path, "%PDF-1.4\n"));
  SharingParams* params =
      [[SharingParams alloc] initWithScenario:SharingScenario::TabShareButton];
  params.filePath = base::apple::FilePathToNSURL(file_path);

  base::RunLoop run_loop;
  NSMutableArray* captured_items = [NSMutableArray array];
  ExpectPresentation(&run_loop, captured_items);

  ActivityServiceCoordinator* coordinator = CreateCoordinator(params);
  [coordinator start];

  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(activity_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  ASSERT_EQ(2U, captured_items.count);
  ChromeActivityFileSource* file_source =
      base::apple::ObjCCast<ChromeActivityFileSource>(captured_items[0]);
  EXPECT_TRUE(file_source);
  EXPECT_EQ(page1_activity_item, captured_items[1]);
}

// Tests that entering the background after the Share Sheet has already been
// presented dismisses the presented view controller.
TEST_F(ActivityServiceCoordinatorTest,
       ApplicationDidEnterBackground_DismissesPresentedViewController) {
  AppendWebState(GURL(kPage1URL), kPage1Title, kCanonicalPage1URL,
                 [[NSObject alloc] init]);

  OCMStub([activity_view_controller_mock_ presentingViewController])
      .andReturn(base_view_controller_);

  base::RunLoop run_loop;
  ExpectPresentation(&run_loop);
  OCMExpect([base_view_controller_mock_ dismissViewControllerAnimated:YES
                                                           completion:nil]);

  id<ActivityServicePresentation> presentation_provider =
      OCMStrictProtocolMock(@protocol(ActivityServicePresentation));

  ActivityServiceCoordinator* coordinator = CreateCoordinator();
  coordinator.presentationProvider = presentation_provider;
  [coordinator start];

  run_loop.Run();

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];

  EXPECT_OCMOCK_VERIFY(activity_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY((id)presentation_provider);
}
