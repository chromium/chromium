// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_coordinator.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <deque>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/values.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_ios_unit_test_support.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/send_tab_to_self_commands.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activities/copy_activity.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_presentation.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/canonical_url_retriever.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_file_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_image_source.h"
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
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kPage1URL[] = "https://page1.example/";
constexpr char kPage2URL[] = "https://page2.example/";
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
    presentation_provider_mock_ =
        OCMStrictProtocolMock(@protocol(ActivityServicePresentation));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    StartDispatchingCommandHandlers(dispatcher);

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
    EXPECT_OCMOCK_VERIFY(static_cast<id>(presentation_provider_mock_));
    presentation_provider_mock_ = nil;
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

  // Registers mocked share command handlers on `dispatcher`.
  void StartDispatchingCommandHandlers(CommandDispatcher* dispatcher) {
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
    command_handler_mocks_ = [command_handler_mocks_
                                  ?: @[] arrayByAddingObjectsFromArray:@[
      mock_browser_coordinator_handler, mock_find_in_page_handler,
      mock_send_tab_to_self_handler, mock_bookmarks_handler, mock_help_handler
    ]];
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
  }

  // Creates a coordinator using default `SharingParams` when `params` is `nil`,
  // optionally targeting `target_browser`.
  ActivityServiceCoordinator* CreateCoordinator(
      SharingParams* params = nil,
      Browser* target_browser = nullptr) {
    SharingParams* sharing_params =
        params
            ?: [[SharingParams alloc]
                   initWithScenario:SharingScenario::TabShareButton];
    [coordinator_ stop];
    coordinator_ = [[ActivityServiceCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:target_browser ?: browser_.get()
                            params:sharing_params
                        sourceView:source_view_
                        sourceRect:CGRectZero];
    coordinator_.presentationProvider = presentation_provider_mock_;
    return coordinator_;
  }

  // Returns a scoped runner that stops and clears `coordinator_` on scope exit.
  base::ScopedClosureRunner MakeCoordinatorCleanup() {
    return base::ScopedClosureRunner(
        base::BindOnce(&ActivityServiceCoordinatorTest::ResetCoordinator,
                       base::Unretained(this)));
  }

  // Stops and clears `coordinator_`.
  void ResetCoordinator() {
    [coordinator_ stop];
    coordinator_ = nil;
  }

  // Creates a temporary PDF file and populates `out_coordinator` with a
  // coordinator configured to share it.
  void CreateFileCoordinator(ActivityServiceCoordinator** out_coordinator) {
    base::FilePath file_path = temp_dir_.GetPath().Append("document.pdf");
    ASSERT_TRUE(base::WriteFile(file_path, "%PDF-1.4\n"));
    SharingParams* params = [[SharingParams alloc]
        initWithScenario:SharingScenario::TabShareButton];
    params.filePath = base::apple::FilePathToNSURL(file_path);
    *out_coordinator = CreateCoordinator(params);
  }

  // Expects `UIActivityViewController` creation and presentation, optionally
  // populating `captured_items`, `captured_activities`, and
  // `captured_excluded_types`, and quitting `run_loop` once presented.
  void ExpectPresentation(base::RunLoop* run_loop,
                          NSMutableArray* captured_items = nil,
                          NSMutableArray* captured_activities = nil,
                          NSMutableArray* captured_excluded_types = nil) {
    OCMExpect(
        [activity_view_controller_mock_
            initWithActivityItems:[OCMArg checkWithBlock:^BOOL(NSArray* items) {
              [captured_items setArray:items];
              return YES;
            }]
            applicationActivities:[OCMArg checkWithBlock:^BOOL(
                                              NSArray* activities) {
              [captured_activities setArray:activities];
              return YES;
            }]])
        .andReturn(activity_view_controller_mock_);

    if (captured_excluded_types) {
      OCMExpect([activity_view_controller_mock_
          setExcludedActivityTypes:[OCMArg checkWithBlock:^BOOL(
                                               NSArray* excluded_types) {
            [captured_excluded_types setArray:excluded_types];
            return YES;
          }]]);
    }

    OCMStubRecorder* expectation = OCMExpect([base_view_controller_mock_
        presentViewController:activity_view_controller_mock_
                     animated:YES
                   completion:nil]);
    if (run_loop) {
      auto quit_closure = run_loop->QuitClosure();
      expectation.andDo(^(NSInvocation*) {
        quit_closure.Run();
      });
    }
  }

  // Rejects any presentation of a view controller on `base_view_controller_`.
  void RejectPresentation() {
    OCMReject([base_view_controller_mock_ presentViewController:[OCMArg any]
                                                       animated:YES
                                                     completion:[OCMArg any]]);
  }

  // Expects `activityServiceDidEndPresenting` on `presentation_provider_mock_`,
  // quitting `run_loop` when non-null.
  void ExpectEndPresenting(base::RunLoop* run_loop = nullptr) {
    if (run_loop) {
      base::RepeatingClosure quit_closure = run_loop->QuitClosure();
      OCMExpect([presentation_provider_mock_ activityServiceDidEndPresenting])
          .andDo(^(NSInvocation*) {
            quit_closure.Run();
          });
      return;
    }
    OCMExpect([presentation_provider_mock_ activityServiceDidEndPresenting]);
  }

  // Drains tasks already posted to the current sequence (such as pending fake
  // JS execution callbacks) before verifying `OCMReject` expectations.
  void DrainCurrentSequence() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  UIViewController* base_view_controller_;
  id base_view_controller_mock_;
  UIView* source_view_;
  id<ActivityServicePresentation> presentation_provider_mock_;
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
  FakePasteboard fake_pasteboard_;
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

  base::RunLoop run_loop;
  NSMutableArray* captured_items = [NSMutableArray array];
  ExpectPresentation(&run_loop, captured_items);

  ActivityServiceCoordinator* coordinator = nil;
  ASSERT_NO_FATAL_FAILURE(CreateFileCoordinator(&coordinator));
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

// Tests that starting page sharing while an uncommitted navigation is displayed
// aborts presentation and notifies the presentation provider.
TEST_F(ActivityServiceCoordinatorTest,
       ShareCurrentPage_UncommittedNavigationAtStartAbortsPresentation) {
  web::FakeWebState* web_state =
      AppendWebState(GURL(kPage2URL), kPage1Title, kCanonicalPage1URL,
                     [[NSObject alloc] init]);
  web_state->SetLastCommittedURL(GURL(kPage1URL));

  RejectPresentation();
  ExpectEndPresenting();

  ActivityServiceCoordinator* coordinator = CreateCoordinator();
  [coordinator start];

  DrainCurrentSequence();

  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(presentation_provider_mock_));
}

// Tests that a URL change during canonical URL retrieval aborts page sharing
// instead of presenting a stale share sheet.
TEST_F(ActivityServiceCoordinatorTest,
       ShareCurrentPage_URLChangeDuringCanonicalURLRetrievalAborts) {
  web::FakeWebState* web_state =
      AppendWebState(GURL(kPage1URL), kPage1Title, kCanonicalPage1URL,
                     [[NSObject alloc] init]);

  RejectPresentation();
  base::RunLoop run_loop;
  ExpectEndPresenting(&run_loop);

  ActivityServiceCoordinator* coordinator = CreateCoordinator();
  [coordinator start];

  web_state->SetCurrentURL(GURL(kPage2URL));
  web_state->SetLastCommittedURL(GURL(kPage2URL));
  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(presentation_provider_mock_));
}

// Tests that a URL change during canonical URL retrieval aborts file sharing
// instead of presenting a stale share sheet.
TEST_F(ActivityServiceCoordinatorTest,
       ShareFile_URLChangeDuringCanonicalURLRetrievalAborts) {
  web::FakeWebState* web_state =
      AppendWebState(GURL(kPage1URL), kPage1Title, kCanonicalPage1URL,
                     [[NSObject alloc] init]);
  web_state->SetContentsMimeType(kMimeTypePDF);

  RejectPresentation();
  base::RunLoop run_loop;
  ExpectEndPresenting(&run_loop);

  ActivityServiceCoordinator* coordinator = nil;
  ASSERT_NO_FATAL_FAILURE(CreateFileCoordinator(&coordinator));
  [coordinator start];

  web_state->SetCurrentURL(GURL(kPage2URL));
  web_state->SetLastCommittedURL(GURL(kPage2URL));
  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(presentation_provider_mock_));
}

// Tests that stopping the coordinator while canonical URL retrieval is in
// flight cancels presentation.
TEST_F(ActivityServiceCoordinatorTest,
       StopDuringCanonicalURLRetrieval_CancelsPresentation) {
  AppendWebState(GURL(kPage1URL), kPage1Title, kCanonicalPage1URL,
                 [[NSObject alloc] init]);

  RejectPresentation();

  ActivityServiceCoordinator* coordinator = CreateCoordinator();
  [coordinator start];
  [coordinator stop];

  DrainCurrentSequence();

  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(presentation_provider_mock_));
}

// Tests that sharing an image excludes native pasteboard copy and routes
// `CopyActivity` writes through `PasteboardService` for regular and
// off-the-record profiles.
TEST_F(ActivityServiceCoordinatorTest,
       ShareImage_ExcludesNativeCopyAndRoutesThroughPasteboardService) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  NSData* expected_png = UIImagePNGRepresentation(image);
  ASSERT_TRUE(expected_png);
  SharingParams* params =
      [[SharingParams alloc] initWithImage:image
                                     title:@"QR Code"
                                  scenario:SharingScenario::QRCodeImage];

  // Regular profile write is unrestricted.
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(PasteboardServiceFactory::GetInstance(),
                            fake_pasteboard_.GetTestingFactory());
  std::unique_ptr<TestProfileIOS> regular_profile = std::move(builder).Build();
  TestBrowser regular_browser(regular_profile.get());
  StartDispatchingCommandHandlers(regular_browser.GetCommandDispatcher());

  NSMutableArray* regular_items = [NSMutableArray array];
  NSMutableArray* regular_activities = [NSMutableArray array];
  NSMutableArray* regular_excluded_types = [NSMutableArray array];
  ExpectPresentation(/*run_loop=*/nullptr, regular_items, regular_activities,
                     regular_excluded_types);
  ActivityServiceCoordinator* regular_coordinator =
      CreateCoordinator(params, &regular_browser);
  base::ScopedClosureRunner stop_regular_coordinator = MakeCoordinatorCleanup();
  [regular_coordinator start];

  EXPECT_TRUE(
      [regular_excluded_types containsObject:UIActivityTypeCopyToPasteboard]);
  ASSERT_EQ(1U, regular_items.count);
  EXPECT_TRUE(
      [regular_items[0] isKindOfClass:[ChromeActivityImageSource class]]);
  CopyActivity* regular_copy =
      base::apple::ObjCCast<CopyActivity>(regular_activities.firstObject);
  ASSERT_TRUE(regular_copy);
  [regular_copy performActivity];
  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_FALSE(*fake_pasteboard_.last_is_off_the_record());
  ASSERT_TRUE(fake_pasteboard_.last_options().has_value());
  EXPECT_FALSE(fake_pasteboard_.last_options()->local_only);
  EXPECT_EQ(std::nullopt, fake_pasteboard_.last_options()->expiration);
  EXPECT_NSEQ(@[ @{UTTypePNG.identifier : expected_png} ],
              fake_pasteboard_.items());
  stop_regular_coordinator.RunAndReset();

  // Off-the-record profile write is local-only and expires.
  fake_pasteboard_.Reset();
  TestProfileIOS* otr_profile =
      regular_profile->CreateOffTheRecordProfileWithTestingFactories(
          {TestProfileIOS::TestingFactory{
              PasteboardServiceFactory::GetInstance(),
              fake_pasteboard_.GetTestingFactory()}});
  TestBrowser otr_browser(otr_profile);
  StartDispatchingCommandHandlers(otr_browser.GetCommandDispatcher());

  NSMutableArray* otr_activities = [NSMutableArray array];
  NSMutableArray* otr_excluded_types = [NSMutableArray array];
  ExpectPresentation(/*run_loop=*/nullptr, /*captured_items=*/nil,
                     otr_activities, otr_excluded_types);
  ActivityServiceCoordinator* otr_coordinator =
      CreateCoordinator(params, &otr_browser);
  base::ScopedClosureRunner stop_otr_coordinator = MakeCoordinatorCleanup();
  [otr_coordinator start];

  EXPECT_TRUE(
      [otr_excluded_types containsObject:UIActivityTypeCopyToPasteboard]);
  CopyActivity* otr_copy =
      base::apple::ObjCCast<CopyActivity>(otr_activities.firstObject);
  ASSERT_TRUE(otr_copy);
  [otr_copy performActivity];
  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_TRUE(*fake_pasteboard_.last_is_off_the_record());
  ASSERT_TRUE(fake_pasteboard_.last_options().has_value());
  EXPECT_TRUE(fake_pasteboard_.last_options()->local_only);
  EXPECT_EQ(kRestrictedPasteboardExpiration,
            fake_pasteboard_.last_options()->expiration);
  EXPECT_NSEQ(@[ @{UTTypePNG.identifier : expected_png} ],
              fake_pasteboard_.items());
  stop_otr_coordinator.RunAndReset();

  EXPECT_OCMOCK_VERIFY(activity_view_controller_mock_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_mock_);
}
