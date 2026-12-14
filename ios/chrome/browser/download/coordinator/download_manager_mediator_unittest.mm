// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/coordinator/download_manager_mediator.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/download/model/document_download_tab_helper.h"
#import "ios/chrome/browser/download/model/download_directory_util.h"
#import "ios/chrome/browser/download/model/download_manager_tab_helper.h"
#import "ios/chrome/browser/download/model/external_app_util.h"
#import "ios/chrome/browser/drive/model/drive_tab_helper.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/fakes/fake_download_manager_consumer.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/net_errors.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

using base::test::ios::WaitUntilConditionOrTimeout;

namespace {

// Constants for configuring a fake download task.
const char kTestUrl[] = "https://chromium.test/download.txt";
const char kSameDomainURL[] = "https://chromium.test/page";
const char kCrossDomainURL[] = "https://otherdomain.test/page";
const char kCrossDomainURL2[] = "https://yetanotherdomain.test/page";
const char kTestMimeType[] = "text/html";
const int64_t kTestTotalBytes = 10;
const int64_t kTestReceivedBytes = 0;
const base::FilePath::CharType kTestSuggestedFileName[] =
    FILE_PATH_LITERAL("important_file.zip");

}  // namespace

// Test fixture for testing DownloadManagerMediator class.
class DownloadManagerMediatorTest : public PlatformTest {
 protected:
  DownloadManagerMediatorTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        consumer_([[FakeDownloadManagerConsumer alloc] init]),
        application_(OCMClassMock([UIApplication class])) {
    OCMStub([application_ sharedApplication]).andReturn(application_);
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(profile_.get());
    DocumentDownloadTabHelper::CreateForWebState(web_state_.get());
    DownloadManagerTabHelper::CreateForWebState(web_state_.get());
    DriveTabHelper::CreateForWebState(web_state_.get());

    std::unique_ptr<web::FakeDownloadTask> task =
        std::make_unique<web::FakeDownloadTask>(GURL(kTestUrl), kTestMimeType);
    task->SetWebState(web_state_.get());
    task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
    task_ = task.get();
    DownloadManagerTabHelper::FromWebState(web_state_.get())
        ->SetCurrentDownload(std::move(task));

    delegate_ = OCMProtocolMock(@protocol(DownloadManagerTabHelperDelegate));
    DownloadManagerTabHelper::FromWebState(web_state_.get())
        ->SetDelegate(delegate_);
    OCMStub(
        [delegate_
            downloadManagerTabHelperDidChangeState:(DownloadManagerTabHelper*)
                                                       [OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          mediator_.UpdateConsumer();
        });
  }
  ~DownloadManagerMediatorTest() override {
    // Ensure all background tasks complete before destroying test fixtures.
    // This is necessary when kDownloadList is enabled, as DownloadRecordService
    // initializes on a background thread.
    if (IsDownloadListEnabled()) {
      task_environment_.RunUntilIdle();
    }
    [application_ stopMocking];
  }

  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    test::SetDownloadsDirectoryForTesting(&temp_dir_.GetPath());
  }

  void TearDown() override {
    task_environment_.RunUntilIdle();
    test::SetDownloadsDirectoryForTesting(nullptr);
    PlatformTest::TearDown();
  }

  // Writes a dummy downloaded file at `task()`'s temp response path so the
  // file move completes and populates the final path.
  void CreateDownloadedTempFile() {
    const base::FilePath response_path = task()->GetResponsePath();
    ASSERT_FALSE(response_path.empty());
    ASSERT_TRUE(base::CreateDirectory(response_path.DirName()));
    ASSERT_TRUE(base::WriteFile(response_path, "test_content"));
  }

  web::FakeDownloadTask* task() { return task_; }

 protected:
  // ScopedTestingLocalState needed for the authentication service.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::ScopedTempDir temp_dir_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::FakeWebState> web_state_;
  DownloadManagerMediator mediator_;
  FakeDownloadManagerConsumer* consumer_;
  id application_;
  id delegate_;
  raw_ptr<web::FakeDownloadTask> task_;
};
// Tests starting the download and immediately destroying the task.
// DownloadManagerMediator should not crash.
TEST_F(DownloadManagerMediatorTest, DestroyTaskAfterStart) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kTestUrl), kTestMimeType);
  task->SetWebState(web_state_.get());
  mediator_.SetDownloadTask(task.get());
  mediator_.StartDownloading();
  task.reset();
}

// Tests starting the download. Verifies that download task is started and its
// file writer is configured to write into Chrome's temporary download
// directory.
TEST_F(DownloadManagerMediatorTest, StartTempDownload) {
  task()->SetIdentifier(@"test_id");
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);
  mediator_.StartDownloading();

  // Starting download is async for task and sync for consumer.
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return task()->GetState() == web::DownloadTask::State::kInProgress;
      }));

  // Download file should be located in tmp directory during the download.
  base::FilePath tmp_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&tmp_dir));
  EXPECT_TRUE(tmp_dir.IsParent(task()->GetResponsePath()));

  // Once downloaded, the file should be located in download directory.
  ASSERT_NO_FATAL_FAILURE(CreateDownloadedTempFile());
  task()->SetDone(true);
  mediator_.UpdateConsumer();
  base::FilePath download_dir;
  GetDownloadsDirectory(&download_dir);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  ASSERT_TRUE(WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForDownloadTimeout, true, ^{
        return !mediator_.GetDownloadPath().empty();
      }));
  EXPECT_TRUE(download_dir.IsParent(mediator_.GetDownloadPath()));
}

// Tests starting the download. Verifies that download task is started and its
// file writer is configured to write into Chrome's Documents download
// directory.
TEST_F(DownloadManagerMediatorTest, StartDownload) {
  task()->SetIdentifier(@"test_id");
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);
  mediator_.StartDownloading();

  // Starting download is async for task and sync for consumer.
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return task()->GetState() == web::DownloadTask::State::kInProgress;
      }));

  ASSERT_NO_FATAL_FAILURE(CreateDownloadedTempFile());
  task()->SetDone(true);
  mediator_.UpdateConsumer();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  // Download file should be located in download directory.
  base::FilePath download_dir;
  GetDownloadsDirectory(&download_dir);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return download_dir.IsParent(mediator_.GetDownloadPath());
      }));

  // Updates the consumer once the file has been moved.
  mediator_.SetDownloadTask(task());
}

// Tests that consumer is updated right after it's set.
TEST_F(DownloadManagerMediatorTest, ConsumerInstantUpdate) {
  OCMStub([application_ canOpenURL:GetGoogleDriveAppURL()]).andReturn(YES);

  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);
  mediator_.StartDownloading();

  // Starting download is async for task and sync for consumer.
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return task()->GetState() == web::DownloadTask::State::kInProgress;
      }));

  task()->SetDone(true);
  task()->SetTotalBytes(kTestTotalBytes);
  task()->SetReceivedBytes(kTestReceivedBytes);
  task()->SetPercentComplete(80);

  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  EXPECT_FALSE(consumer_.installDriveButtonVisible);
  EXPECT_EQ(base::FilePath(kTestSuggestedFileName),
            base::apple::NSStringToFilePath(consumer_.fileName));
  EXPECT_EQ(kTestTotalBytes, consumer_.countOfBytesExpectedToReceive);
  EXPECT_EQ(kTestReceivedBytes, consumer_.countOfBytesReceived);
  EXPECT_FLOAT_EQ(0.8f, consumer_.progress);
}

// Tests that consumer changes the state to DownloadManagerState::kFailed if
// task competed with an error.
TEST_F(DownloadManagerMediatorTest, ConsumerFailedStateUpdate) {
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  task()->SetState(web::DownloadTask::State::kFailed);
  task()->SetErrorCode(net::ERR_INTERNET_DISCONNECTED);
  EXPECT_EQ(DownloadManagerState::kFailed, consumer_.state);
}

// Tests that consumer changes the state to DownloadManagerState::kSucceeded if
// task competed without an error.
TEST_F(DownloadManagerMediatorTest, ConsumerSucceededStateUpdate) {
  OCMStub([application_ canOpenURL:GetGoogleDriveAppURL()]).andReturn(YES);

  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);
  mediator_.StartDownloading();

  // Starting download is async for task and sync for consumer.
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return task()->GetState() == web::DownloadTask::State::kInProgress;
      }));

  task()->SetDone(true);
  mediator_.UpdateConsumer();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  EXPECT_FALSE(consumer_.installDriveButtonVisible);
}

// Tests that consumer changes the state to DownloadManagerState::kSucceeded if
// task competed without an error and Google Drive app is not installed.
TEST_F(DownloadManagerMediatorTest,
       ConsumerSucceededStateUpdateWithoutDriveAppInstalled) {
  OCMStub([application_ canOpenURL:GetGoogleDriveAppURL()]).andReturn(NO);

  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);
  mediator_.StartDownloading();

  // Starting download is async for task and sync for consumer.
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return task()->GetState() == web::DownloadTask::State::kInProgress;
      }));

  task()->SetDone(true);
  mediator_.UpdateConsumer();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  EXPECT_TRUE(consumer_.installDriveButtonVisible);
}

// Tests that consumer changes the state to DownloadManagerState::kInProgress if
// the task has started.
TEST_F(DownloadManagerMediatorTest, ConsumerInProgressStateUpdate) {
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  task()->Start(base::FilePath());
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  EXPECT_EQ(0.0, consumer_.progress);
}

// Tests that consumer stays in DownloadManagerState::kInProgress if the task is
// complete but the scanner is still processing.
TEST_F(DownloadManagerMediatorTest, ConsumerInProgressStateWhileScanning) {
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  task()->SetDone(true);
  DownloadManagerTabHelper::FromWebState(web_state_.get())
      ->SetIsScannerProcessingForTesting(true);

  mediator_.UpdateConsumer();
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);

  DownloadManagerTabHelper::FromWebState(web_state_.get())
      ->SetIsScannerProcessingForTesting(false);
  mediator_.UpdateConsumer();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
}

// Tests that setting the consumer twice when the download is complete will only
// move it once.
TEST_F(DownloadManagerMediatorTest, SetConsumerAfterDownloadComplete) {
  task()->SetIdentifier(@"test_id");
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);
  mediator_.StartDownloading();

  // Starting download is async for task and sync for consumer.
  EXPECT_EQ(DownloadManagerState::kInProgress, consumer_.state);
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(base::test::ios::kWaitForDownloadTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return task()->GetState() == web::DownloadTask::State::kInProgress;
      }));

  // Download file should be located in tmp directory during the download.
  base::FilePath tmp_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&tmp_dir));
  EXPECT_TRUE(tmp_dir.IsParent(task()->GetResponsePath()));

  // Once downloaded, the file should be located in download directory.
  ASSERT_NO_FATAL_FAILURE(CreateDownloadedTempFile());
  task()->SetDone(true);
  mediator_.UpdateConsumer();
  base::FilePath download_dir;
  GetDownloadsDirectory(&download_dir);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  ASSERT_TRUE(WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForDownloadTimeout, true, ^{
        return !mediator_.GetDownloadPath().empty();
      }));
  base::FilePath file_path = mediator_.GetDownloadPath();
  EXPECT_TRUE(download_dir.IsParent(file_path));

  // Set the consumer a second time.
  mediator_.SetConsumer(consumer_);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return consumer_.state == DownloadManagerState::kSucceeded; }));
  EXPECT_TRUE(download_dir.IsParent(file_path));
  EXPECT_EQ(file_path, mediator_.GetDownloadPath());
}

// Tests that calling `mediator_.SetGoogleDriveAppInstalled()` does inform the
// consumer accordingly.
TEST_F(DownloadManagerMediatorTest, SetGoogleDriveAppInstalled) {
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  // Set Google Drive app installed.
  mediator_.SetGoogleDriveAppInstalled(true);
  mediator_.UpdateConsumer();
  EXPECT_FALSE(consumer_.installDriveButtonVisible);

  // Set Google Drive app not installed.
  mediator_.SetGoogleDriveAppInstalled(false);
  mediator_.UpdateConsumer();
  EXPECT_TRUE(consumer_.installDriveButtonVisible);

  // Set Google Drive app installed again.
  mediator_.SetGoogleDriveAppInstalled(true);
  mediator_.UpdateConsumer();
  EXPECT_FALSE(consumer_.installDriveButtonVisible);
}

// Tests that calling `UpdateConsumer()` rechecks whether Google Drive app is
// installed.
TEST_F(DownloadManagerMediatorTest,
       UpdateConsumerRechecksGoogleDriveAppInstalled) {
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  mediator_.SetGoogleDriveAppInstalled(YES);
  EXPECT_FALSE(consumer_.installDriveButtonVisible);

  mediator_.SetGoogleDriveAppInstalled(NO);
  EXPECT_TRUE(consumer_.installDriveButtonVisible);

  mediator_.SetGoogleDriveAppInstalled(YES);
  EXPECT_FALSE(consumer_.installDriveButtonVisible);
}

// Tests the diplay origin logic.
TEST_F(DownloadManagerMediatorTest, DisplayOrigin) {
  if (!base::ios::IsRunningOnOrLater(18, 2, 0)) {
    // Origin logic is only available on iOS18.2.
    return;
  }
  web_state_->SetCurrentURL(GURL(kSameDomainURL));
  auto mediator = std::make_unique<DownloadManagerMediator>();
  mediator->SetDownloadTask(task());
  mediator->SetConsumer(consumer_);

  // WebState and task have the same domain.
  mediator->UpdateConsumer();
  EXPECT_NSEQ(consumer_.originatingHost,
              base::SysUTF8ToNSString(GURL(kSameDomainURL).GetHost()));

  // WebState and task have different domains.
  web_state_->SetCurrentURL(GURL(kCrossDomainURL));
  mediator->UpdateConsumer();
  EXPECT_NSEQ(consumer_.originatingHost,
              base::SysUTF8ToNSString(GURL(kSameDomainURL).GetHost()));

  // Navigate back, origin should still be visible.
  web_state_->SetCurrentURL(GURL(kSameDomainURL));
  mediator->UpdateConsumer();
  EXPECT_NSEQ(consumer_.originatingHost,
              base::SysUTF8ToNSString(GURL(kSameDomainURL).GetHost()));

  // Reset Mediator.
  web_state_->SetCurrentURL(GURL(kSameDomainURL));
  mediator = std::make_unique<DownloadManagerMediator>();
  mediator->SetDownloadTask(task());
  mediator->SetConsumer(consumer_);

  // Check that the originating host is used.
  task()->SetRedirectedURL(GURL(kCrossDomainURL2));
  task()->SetOriginatingHost(
      base::SysUTF8ToNSString(GURL(kCrossDomainURL).GetHost()));
  mediator->UpdateConsumer();
  EXPECT_NSEQ(consumer_.originatingHost,
              base::SysUTF8ToNSString(GURL(kCrossDomainURL).GetHost()));
}

// Tests that rapid progress updates are throttled so consumer is not updated
// on every single progress change.
TEST_F(DownloadManagerMediatorTest, ConsumerProgressThrottling) {
  mediator_.SetDownloadTask(task());
  mediator_.SetConsumer(consumer_);

  task()->Start(base::FilePath());
  EXPECT_EQ(0.0f, consumer_.progress);

  // First progress update triggers consumer immediately.
  task()->SetPercentComplete(10);
  EXPECT_EQ(0.1f, consumer_.progress);

  // Immediate subsequent progress update while timer is running should be
  // throttled.
  task()->SetPercentComplete(20);
  EXPECT_EQ(0.1f, consumer_.progress);

  // Fast forward past the throttling interval (100ms).
  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(0.2f, consumer_.progress);
}
