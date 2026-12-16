// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive_file_picker/coordinator/root_drive_file_picker_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/types/expected.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/drive/model/drive_list.h"
#import "ios/chrome/browser/drive/model/drive_service_factory.h"
#import "ios/chrome/browser/drive/model/test_drive_list.h"
#import "ios/chrome/browser/drive/model/test_drive_service.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_metrics_constants.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/fake_drive_file_picker_handler.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_constants.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_mutator.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_navigation_controller.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/chrome/browser/web/model/choose_file/fake_choose_file_controller.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

// Test fixture for testing `RootDriveFilePickerCoordinator` class.
class RootDriveFilePickerCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() final {
    PlatformTest::SetUp();
    animations_were_enabled_ = [UIView areAnimationsEnabled];
    [UIView setAnimationsEnabled:NO];
    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    browser_ = std::make_unique<TestBrowser>(profile_);
    handler_ = [[FakeDriveFilePickerHandler alloc] init];
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:handler_
                             forProtocol:@protocol(DriveFilePickerCommands)];
    fake_web_state_ = std::make_unique<web::FakeWebState>();
    ChooseFileTabHelper::CreateForWebState(fake_web_state_.get());
    coordinator_ = [[RootDriveFilePickerCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                          webState:fake_web_state_.get()
                     forComposebox:NO];
    StartChoosingFiles();
  }

  // Starts file selection in the WebState.
  void StartChoosingFiles() {
    ChooseFileTabHelper* tab_helper =
        ChooseFileTabHelper::FromWebState(fake_web_state_.get());
    auto controller = std::make_unique<FakeChooseFileController>(
        ChooseFileEvent::Builder()
            .SetAllowMultipleFiles(false)
            .SetHasSelectedFile(false)
            .SetWebState(fake_web_state_.get())
            .Build());
    tab_helper->StartChoosingFiles(std::move(controller));
  }

  // Signs in a fake identity.
  void SignIn() {
    FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(fake_identity);
    AuthenticationService* auth_service =
        AuthenticationServiceFactory::GetForProfile(profile_);
    auth_service->SignIn(fake_identity,
                         signin_metrics::AccessPoint::kStartPage);
  }

  DriveFilePickerNavigationController* NavigationController() {
    return base::apple::ObjCCastStrict<DriveFilePickerNavigationController>(
        base_view_controller_.presentedViewController);
  }

  DriveFilePickerTableViewController* TopViewController() {
    return base::apple::ObjCCastStrict<DriveFilePickerTableViewController>(
        NavigationController().topViewController);
  }

  void WaitForTransitions() {
    if (base_view_controller_.transitionCoordinator ||
        NavigationController().transitionCoordinator) {
      EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
          base::test::ios::kWaitForUIElementTimeout, ^bool {
            return base_view_controller_.transitionCoordinator == nil &&
                   NavigationController().transitionCoordinator == nil;
          }));
    }
  }

  // Browses into `item_id` using a queued `TestDriveList` returning `items`.
  void BrowseAndLoad(NSString* item_id, std::vector<DriveItem> items) {
    WaitForTransitions();
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    DriveListResult result;
    result.items = std::move(items);
    auto drive_list = std::make_unique<TestDriveList>(identity);
    drive_list->SetDriveListResult(result);
    TestDriveList* raw_list = drive_list.get();
    static_cast<drive::TestDriveService*>(
        drive::DriveServiceFactory::GetForProfile(profile_))
        ->SetDriveList(std::move(drive_list));

    raw_list->SetListItemsCompletionQuitClosure(
        task_environment_.QuitClosure());
    [TopViewController().mutator selectOrDeselectDriveItem:item_id];
    task_environment_.RunUntilQuit();
    raw_list->SetListItemsCompletionQuitClosure(base::DoNothing());
    WaitForTransitions();
  }

  BOOL PresentationControllerShouldDismiss() {
    UIPresentationController* presentation_controller =
        NavigationController().presentationController;
    return [presentation_controller.delegate
        presentationControllerShouldDismiss:presentation_controller];
  }

  // Stubs `[SigninCoordinator signinCoordinatorWithCommand:...]` and returns
  // the captured `ShowSigninCommand` after starting `coordinator_` while signed
  // out.
  ShowSigninCommand* StartSignedOutAndCaptureSigninCommand() {
    mock_signin_coordinator_ = OCMClassMock([SigninCoordinator class]);
    __block ShowSigninCommand* captured_command = nil;
    OCMExpect(
        [mock_signin_coordinator_
            signinCoordinatorWithCommand:[OCMArg
                                             checkWithBlock:^BOOL(
                                                 ShowSigninCommand* command) {
                                               captured_command = command;
                                               return command != nil;
                                             }]
                                 browser:browser_.get()
                      baseViewController:base_view_controller_])
        .andReturn(mock_signin_coordinator_);
    SigninCoordinator* signin_coordinator = mock_signin_coordinator_;
    OCMExpect([signin_coordinator start]);
    OCMExpect([signin_coordinator stop]);
    [coordinator_ start];
    return captured_command;
  }

  void TearDown() final {
    [coordinator_ stop];
    coordinator_ = nil;
    if (mock_signin_coordinator_) {
      EXPECT_OCMOCK_VERIFY(mock_signin_coordinator_);
      [mock_signin_coordinator_ stopMocking];
      mock_signin_coordinator_ = nil;
    }
    [scoped_key_window_.Get() setRootViewController:nil];
    handler_ = nil;
    base_view_controller_ = nil;
    fake_web_state_.reset();
    browser_.reset();
    profile_ = nullptr;
    [UIView setAnimationsEnabled:animations_were_enabled_];
    PlatformTest::TearDown();
  }

  BOOL animations_were_enabled_ = YES;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
  std::unique_ptr<TestBrowser> browser_;
  std::unique_ptr<web::FakeWebState> fake_web_state_;
  FakeDriveFilePickerHandler* handler_;
  RootDriveFilePickerCoordinator* coordinator_;
  id mock_signin_coordinator_;
};

// TODO(crbug.com/597732879): Re-enable once the flakiness is fixed.
TEST_F(RootDriveFilePickerCoordinatorTest, DISABLED_StartCoordinator) {
  SignIn();
  [coordinator_ start];
}

// Tests the metrics for identity change.
// TODO(crbug.com/597732879): Re-enable once the flakiness is fixed.
TEST_F(RootDriveFilePickerCoordinatorTest, DISABLED_IdentityChange) {
  base::HistogramTester histogram_tester;
  SignIn();
  [coordinator_ start];
  [coordinator_ setSelectedIdentity:[FakeSystemIdentity fakeIdentity2]];
  // The expected bucket is `kChangeAccount` which corresponds to enum 0
  // bucket of `IOS.FilePicker.Drive.AccountSelection` histogram.
  histogram_tester.ExpectBucketCount("IOS.FilePicker.Drive.AccountSelection", 0,
                                     1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.AccountSelection", 1);
}

@interface FakeDriveFilePickerResponseCommands
    : NSObject <DriveFilePickerResponseCommands>

@property(nonatomic, assign) BOOL didPickItemsCalled;
@property(nonatomic, assign) BOOL didCancelCalled;
@property(nonatomic, copy) NSArray<ComposeboxPickerDriveResult*>* pickedItems;

@end

@implementation FakeDriveFilePickerResponseCommands

- (void)driveFilePickerDidPickItems:
    (NSArray<ComposeboxPickerDriveResult*>*)items {
  self.didPickItemsCalled = YES;
  self.pickedItems = items;
}

- (void)driveFilePickerDidCancel {
  self.didCancelCalled = YES;
}

@end

// Tests that stopping the coordinator for composebox before picking items calls
// `driveFilePickerDidCancel` on the response handler and does not record web
// file picker metrics.
TEST_F(RootDriveFilePickerCoordinatorTest, StopForComposeboxCallsDidCancel) {
  base::test::ScopedFeatureList feature_list(kIOSChooseFromDriveSignedOut);
  base::HistogramTester histogram_tester;
  SignIn();
  RootDriveFilePickerCoordinator* composebox_coordinator =
      [[RootDriveFilePickerCoordinator alloc]
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()
                            webState:fake_web_state_.get()
                       forComposebox:YES];
  FakeDriveFilePickerResponseCommands* response_handler =
      [[FakeDriveFilePickerResponseCommands alloc] init];
  composebox_coordinator.responseHandler = response_handler;

  [composebox_coordinator start];
  EXPECT_FALSE(response_handler.didCancelCalled);

  [composebox_coordinator stop];
  EXPECT_TRUE(response_handler.didCancelCalled);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.SignIn.Status", 0);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.Outcome", 0);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.SearchOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.FilePicker.Drive.NumberOfSubmittedFiles", 0);
}

// Tests that cancelling sign-in while signed out does not record file picker
// outcome metrics.
TEST_F(RootDriveFilePickerCoordinatorTest,
       SignedOutSignInCancelledDoesNotRecordOutcome) {
  base::test::ScopedFeatureList feature_list(kIOSChooseFromDriveSignedOut);
  base::HistogramTester histogram_tester;

  ShowSigninCommand* command = StartSignedOutAndCaptureSigninCommand();
  ASSERT_TRUE(command);
  ASSERT_TRUE(command.completion);

  command.completion(mock_signin_coordinator_,
                     base::unexpected(SigninCoordinatorResultCanceledByUser));
  [coordinator_ stop];

  histogram_tester.ExpectUniqueSample(
      "IOS.FilePicker.Drive.SignIn.Status",
      FilePickerDriveSignInStatus::kSignedOutWithoutAccountOnDevice, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.FilePicker.Drive.SignIn.Result",
      FilePickerDriveSignInResult::kSignInCanceled, 1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.Outcome", 0);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.SearchOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.FilePicker.Drive.NumberOfSubmittedFiles", 0);
}

// Tests that completing sign-in while signed out starts the file picker and
// records outcome metrics when stopped.
TEST_F(RootDriveFilePickerCoordinatorTest,
       SignedOutSignInSuccessRecordsOutcomeOnStop) {
  base::test::ScopedFeatureList feature_list(kIOSChooseFromDriveSignedOut);
  base::HistogramTester histogram_tester;

  ShowSigninCommand* command = StartSignedOutAndCaptureSigninCommand();
  ASSERT_TRUE(command);
  ASSERT_TRUE(command.completion);

  SignIn();
  command.completion(mock_signin_coordinator_,
                     [FakeSystemIdentity fakeIdentity1]);
  [coordinator_ stop];
  // Calling `-stop` a second time must not double-record outcome metrics.
  [coordinator_ stop];

  histogram_tester.ExpectUniqueSample(
      "IOS.FilePicker.Drive.SignIn.Status",
      FilePickerDriveSignInStatus::kSignedOutWithoutAccountOnDevice, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.FilePicker.Drive.SignIn.Result",
      FilePickerDriveSignInResult::kSignInSuccess, 1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.Outcome", 1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.SearchOutcome", 1);
  histogram_tester.ExpectTotalCount(
      "IOS.FilePicker.Drive.NumberOfSubmittedFiles", 1);
}

// Tests that `presentationControllerShouldDismiss:` returns YES after popping a
// subfolder with a selected file back to its parent or root.
TEST_F(RootDriveFilePickerCoordinatorTest,
       PresentationShouldDismissAfterPoppingSubfolderWithSelection) {
  SignIn();
  [coordinator_ start];
  ASSERT_TRUE(PresentationControllerShouldDismiss());

  DriveItem folder;
  folder.identifier = @"folder_1";
  folder.name = @"Folder 1";
  folder.is_folder = true;
  DriveItem file_in_my_drive;
  file_in_my_drive.identifier = @"file_1";
  file_in_my_drive.name = @"File 1";
  file_in_my_drive.can_download = true;
  BrowseAndLoad(kDriveFilePickerMyDriveItemIdentifier,
                {folder, file_in_my_drive});

  DriveItem file_in_folder;
  file_in_folder.identifier = @"file_2";
  file_in_folder.name = @"File 2";
  file_in_folder.can_download = true;
  BrowseAndLoad(@"folder_1", {file_in_folder});

  // Selecting in a nested subfolder forbids dismissal; popping back to My Drive
  // restores it.
  UIViewController* nested_vc = TopViewController();
  [TopViewController().mutator selectOrDeselectDriveItem:@"file_2"];
  EXPECT_FALSE(PresentationControllerShouldDismiss());
  [TopViewController().mutator hideSearchItemsOrBrowseBack];
  EXPECT_EQ(2u, NavigationController().viewControllers.count);
  EXPECT_TRUE(PresentationControllerShouldDismiss());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return nested_vc.parentViewController == nil &&
               NavigationController().transitionCoordinator == nil;
      }));

  // Selecting in My Drive forbids dismissal; popping back to root restores it.
  [TopViewController().mutator selectOrDeselectDriveItem:@"file_1"];
  EXPECT_FALSE(PresentationControllerShouldDismiss());
  [TopViewController().mutator hideSearchItemsOrBrowseBack];
  EXPECT_EQ(1u, NavigationController().viewControllers.count);
  EXPECT_TRUE(PresentationControllerShouldDismiss());
}

// Tests that a multi-level UIKit pop tears down nested child coordinators via
// `-didMoveToParentViewController:nil` so root can browse again.
TEST_F(RootDriveFilePickerCoordinatorTest,
       MultiLevelPopViaDidMoveToParentStopsNestedCoordinators) {
  SignIn();
  [coordinator_ start];

  DriveItem folder;
  folder.identifier = @"folder_1";
  folder.name = @"Folder 1";
  folder.is_folder = true;
  BrowseAndLoad(kDriveFilePickerMyDriveItemIdentifier, {folder});
  UIViewController* level_1_view_controller = TopViewController();

  DriveItem file;
  file.identifier = @"file_1";
  file.name = @"File 1";
  file.can_download = true;
  BrowseAndLoad(@"folder_1", {file});
  UIViewController* level_2_view_controller = TopViewController();
  ASSERT_EQ(3u, NavigationController().viewControllers.count);

  [TopViewController().mutator selectOrDeselectDriveItem:@"file_1"];
  EXPECT_FALSE(PresentationControllerShouldDismiss());

  [NavigationController() popToRootViewControllerAnimated:NO];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return level_1_view_controller.parentViewController == nil &&
               level_2_view_controller.parentViewController == nil &&
               NavigationController().transitionCoordinator == nil &&
               PresentationControllerShouldDismiss();
      }));
  EXPECT_EQ(1u, NavigationController().viewControllers.count);

  // Confirm intermediate child coordinators were stopped so root can browse
  // into a folder again.
  BrowseAndLoad(kDriveFilePickerMyDriveItemIdentifier, {file});
  EXPECT_EQ(2u, NavigationController().viewControllers.count);
}

// Tests that stacked Drive file picker view controllers populate `title` for
// UIKit's navigation bar back button and back-history menu, including while
// search mode hides the visible navigation bar title.
TEST_F(RootDriveFilePickerCoordinatorTest,
       NavigationTitlesPopulatedForBackHistoryMenu) {
  SignIn();
  [coordinator_ start];

  NSString* expected_root_title =
      l10n_util::GetNSString(IDS_IOS_DOWNLOAD_MANAGER_GOOGLE_DRIVE);
  NSString* expected_my_drive_title =
      l10n_util::GetNSString(IDS_IOS_DRIVE_FILE_PICKER_MY_DRIVE);

  DriveFilePickerTableViewController* root_vc = TopViewController();
  EXPECT_NSEQ(expected_root_title, root_vc.title);

  // Entering search mode hides the visible title with an empty `titleView`
  // while preserving `title` for the back-history menu; exiting restores the
  // root title view.
  [root_vc.mutator setSearchBarFocused:YES];
  EXPECT_NSEQ(expected_root_title, root_vc.title);
  EXPECT_TRUE(
      [root_vc.navigationItem.titleView isMemberOfClass:[UIView class]]);
  EXPECT_EQ(0u, root_vc.navigationItem.titleView.subviews.count);
  [root_vc.mutator setSearchBarFocused:NO];
  EXPECT_NSEQ(expected_root_title, root_vc.title);
  EXPECT_NSEQ(kDriveFilePickerRootTitleAccessibilityIdentifier,
              root_vc.navigationItem.titleView.accessibilityIdentifier);

  DriveItem folder;
  folder.identifier = @"folder_1";
  folder.name = @"Folder 1";
  folder.is_folder = true;
  BrowseAndLoad(kDriveFilePickerMyDriveItemIdentifier, {folder});
  DriveFilePickerTableViewController* my_drive_vc = TopViewController();
  EXPECT_NSEQ(expected_my_drive_title, my_drive_vc.title);

  BrowseAndLoad(@"folder_1", {});
  DriveFilePickerTableViewController* folder_vc = TopViewController();
  EXPECT_NSEQ(@"Folder 1", folder_vc.title);
}
