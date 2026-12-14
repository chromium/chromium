// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive_file_picker/coordinator/browse_drive_file_picker_coordinator.h"

#import "base/strings/sys_string_conversions.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/drive/model/drive_list.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/browse_drive_file_picker_coordinator_delegate.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_collection.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_image_fetcher.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_metrics_helper.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/fake_drive_file_picker_handler.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller_delegate.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/chrome/browser/web/model/choose_file/fake_choose_file_controller.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {
const FakeSystemIdentity* kPrimaryIdentity = [FakeSystemIdentity fakeIdentity1];
}

// Navigation controller test double that synchronously notifies the popped
// view controller's delegate, mirroring UIKit's behavior when popping from a
// dismissed navigation controller.
@interface SynchronousPopNavigationController : UINavigationController
@end

@implementation SynchronousPopNavigationController

- (UIViewController*)popViewControllerAnimated:(BOOL)animated {
  UIViewController* popped = [super popViewControllerAnimated:NO];
  if ([popped isKindOfClass:[DriveFilePickerTableViewController class]]) {
    DriveFilePickerTableViewController* tableViewController =
        static_cast<DriveFilePickerTableViewController*>(popped);
    [tableViewController.delegate
        driveFilePickerTableViewControllerDidMoveFromParent:
            tableViewController];
  }
  return popped;
}

@end

// Test fixture for testing `BrowseDriveFilePickerCoordinator` class.
class BrowseDriveFilePickerCoordinatorTest : public PlatformTest {
 public:
  BrowseDriveFilePickerCoordinatorTest()
      : shared_factory_(test_url_loader_factory_.GetSafeWeakWrapper()) {}

 protected:
  void SetUp() final {
    PlatformTest::SetUp();
    root_view_controller_ = [[UIViewController alloc] init];
    navigation_controller_ = [[SynchronousPopNavigationController alloc]
        initWithRootViewController:root_view_controller_];
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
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
    metrics_helper_ = [[DriveFilePickerMetricsHelper alloc] init];
    image_fetcher_ =
        std::make_unique<DriveFilePickerImageFetcher>(shared_factory_);
    id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
    std::unique_ptr<DriveFilePickerCollection> collection =
        DriveFilePickerCollection::GetRoot(identity)->GetFolder(
            @"Collection title", nil);
    fake_system_identity_manager_ =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    AuthenticationService* authentication_service =
        AuthenticationServiceFactory::GetForProfile(profile_);
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_);
    fake_system_identity_manager_->AddIdentity(kPrimaryIdentity);
    signin::MakeAccountAvailable(
        identity_manager,
        signin::AccountAvailabilityOptionsBuilder()
            .WithGaiaId(kPrimaryIdentity.gaiaId)
            .Build(base::SysNSStringToUTF8(kPrimaryIdentity.userEmail)));
    authentication_service->SignIn(kPrimaryIdentity,
                                   signin_metrics::AccessPoint::kStartPage);
    coordinator_ = [[BrowseDriveFilePickerCoordinator alloc]
        initWithBaseNavigationViewController:navigation_controller_
                                     browser:browser_.get()
                                    webState:fake_web_state_->GetWeakPtr()
                                  collection:std::move(collection)
                                imageFetcher:image_fetcher_.get()
                                     options:DriveFilePickerOptions::Default()
                               metricsHelper:metrics_helper_];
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

  void TearDown() final {
    [coordinator_ stop];
    coordinator_ = nil;
    handler_ = nil;
    metrics_helper_ = nil;
    image_fetcher_.reset();
    fake_web_state_.reset();
    browser_.reset();
    root_view_controller_ = nil;
    navigation_controller_ = nil;
    fake_system_identity_manager_ = nullptr;
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<FakeSystemIdentityManager> fake_system_identity_manager_;
  UIViewController* root_view_controller_;
  UINavigationController* navigation_controller_;
  std::unique_ptr<TestBrowser> browser_;
  std::unique_ptr<web::FakeWebState> fake_web_state_;
  FakeDriveFilePickerHandler* handler_;
  DriveFilePickerMetricsHelper* metrics_helper_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> shared_factory_;
  std::unique_ptr<DriveFilePickerImageFetcher> image_fetcher_;
  BrowseDriveFilePickerCoordinator* coordinator_;
};

TEST_F(BrowseDriveFilePickerCoordinatorTest, StartCoordinator) {
  [coordinator_ start];
}

// Tests that stopping the coordinator does not re-enter its delegate when UIKit
// synchronously delivers `driveFilePickerTableViewControllerDidMoveFromParent:`
// during `popViewControllerAnimated:`.
TEST_F(BrowseDriveFilePickerCoordinatorTest,
       StopDoesNotReenterDelegateOnSynchronousPop) {
  id mock_delegate = OCMStrictProtocolMock(
      @protocol(BrowseDriveFilePickerCoordinatorDelegate));
  coordinator_.delegate = mock_delegate;

  [coordinator_ start];
  ASSERT_EQ(navigation_controller_.viewControllers.count, 2u);

  [coordinator_ stop];
  EXPECT_EQ(navigation_controller_.viewControllers.count, 1u);
  EXPECT_OCMOCK_VERIFY(mock_delegate);
}
