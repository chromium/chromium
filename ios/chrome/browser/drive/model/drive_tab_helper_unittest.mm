// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive/model/drive_tab_helper.h"

#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/json/json_reader.h"
#import "base/memory/raw_ptr.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#import "components/enterprise/connectors/core/common.h"
#import "components/policy/core/common/policy_types.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/drive/model/upload_task.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/background_cloud_scanner_manager.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/background_cloud_scanner_manager_factory.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/cloud_content_scanning_helper.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/ios_cloud_binary_upload_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/test/fakes/fake_enterprise_commands_handler.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Constants for configuring a fake download task.
const char kTestUrl[] = "https://chromium.test/download.txt";
const char kTestMimeType[] = "text/html";

// Default analysis settings JSON for testing.
constexpr char kWildcardAnalysisSettingsPref[] = R"([
  {
    "service_provider": "google",
    "enable": [
      {"url_list": ["*"], "tags": ["dlp", "malware"]}
    ],
    "block_until_verdict": 1
  }
])";

// Non-blocking analysis settings JSON for testing background DLP scanning.
constexpr char kNonBlockingAnalysisSettingsPref[] = R"([
  {
    "service_provider": "google",
    "enable": [
      {"url_list": ["*"], "tags": ["dlp", "malware"]}
    ],
    "block_until_verdict": 0
  }
])";

}  // namespace

// DriveTabHelper unit tests.
class DriveTabHelperTest : public PlatformTest {
 protected:
  void SetUp() final {
    PlatformTest::SetUp();
    TestProfileIOS::Builder profile_builder;
    // Prevent real network uploads during non-blocking background DLP scans.
    profile_builder.AddTestingFactory(
        enterprise_connectors::IOSCloudBinaryUploadServiceFactory::
            GetInstance(),
        base::BindOnce(
            []() -> std::unique_ptr<KeyedService> { return nullptr; }));
    profile_ = std::move(profile_builder).Build();

    browser_ = std::make_unique<TestBrowser>(profile_.get());
    BrowserListFactory::GetForProfile(profile_.get())
        ->AddBrowser(browser_.get());

    fake_enterprise_commands_handler_ =
        [[FakeEnterpriseCommandsHandler alloc] init];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:fake_enterprise_commands_handler_
                     forProtocol:@protocol(EnterpriseCommands)];

    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_snackbar_handler_
                     forProtocol:@protocol(SnackbarCommands)];

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_ = web_state.get();
    web_state_->SetBrowserState(profile_.get());
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate(true));
    web_state_->WasShown();

    download_task_ =
        std::make_unique<web::FakeDownloadTask>(GURL(kTestUrl), kTestMimeType);
    download_task_->SetWebState(web_state_);

    SystemIdentityManager* system_identity_manager =
        GetApplicationContext()->GetSystemIdentityManager();
    FakeSystemIdentityManager* fake_system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            system_identity_manager);
    fake_system_identity_manager->AddIdentity(
        [FakeSystemIdentity fakeIdentity1]);

    DriveTabHelper::CreateForWebState(web_state_);
    helper_ = DriveTabHelper::FromWebState(web_state_);
  }

  // Enables the file download connector by setting the appropriate pref.
  void EnableConnector() {
    profile_->GetPrefs()->Set(
        AnalysisConnectorPref(
            enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED),
        *base::JSONReader::Read(kWildcardAnalysisSettingsPref,
                                base::JSON_PARSE_RFC));
  }

  // Enables the file download connector in non-blocking mode so
  // `PrepareCloudContentScanning` delegates to
  // `BackgroundCloudScannerManager`.
  void EnableNonBlockingConnector() {
    fake_browser_dm_token_storage_.SetDMToken("fake_dm_token");
    fake_browser_dm_token_storage_.SetClientId("fake_client_id");
    profile_->GetPrefs()->Set(
        AnalysisConnectorPref(
            enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED),
        *base::JSONReader::Read(kNonBlockingAnalysisSettingsPref,
                                base::JSON_PARSE_RFC));
    profile_->GetPrefs()->SetInteger(
        enterprise_connectors::AnalysisConnectorScopePref(
            enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED),
        policy::POLICY_SCOPE_MACHINE);
  }

  // Returns whether `helper_` currently holds blocking scanning resources.
  bool has_scanning_resources() const {
    return helper_->scanning_resources_ != nullptr;
  }

  // Returns the background DLP scanner manager attached to `profile_`.
  enterprise_connectors::BackgroundCloudScannerManager*
  background_scanner_manager() {
    return enterprise_connectors::BackgroundCloudScannerManagerFactory::
        GetForProfile(profile_.get());
  }

  // Returns a scan completion callback matching `ProcessCompleteDownloadTask`.
  base::OnceCallback<void(bool)> MakeMaybeUploadCallback(
      base::WeakPtr<web::DownloadTask> task) {
    return base::BindOnce(&DriveTabHelper::MaybeUploadDownloadToDrive,
                          helper_->weak_ptr_factory_.GetWeakPtr(), task);
  }

 public:
  void MaybeUploadDownloadToDrive(base::WeakPtr<web::DownloadTask> task,
                                  bool should_proceed) {
    helper_->MaybeUploadDownloadToDrive(task, should_proceed);
  }

  void OnDownloadUpdated(web::DownloadTask* task) {
    helper_->OnDownloadUpdated(task);
  }

 protected:
  web::WebTaskEnvironment task_environment;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::test::ScopedFeatureList scoped_feature_list_;
  policy::FakeBrowserDMTokenStorage fake_browser_dm_token_storage_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  std::unique_ptr<web::FakeDownloadTask> download_task_;
  raw_ptr<DriveTabHelper> helper_;
  FakeEnterpriseCommandsHandler* fake_enterprise_commands_handler_;
  id mock_snackbar_handler_;
};

// Tests that upon `DownloadTask` being destroyed, the `DriveTabHelper` stops
// observing it i.e. removes itself from observers and resets its state.
TEST_F(DriveTabHelperTest, StopsObservingDestroyedDownloadTask) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);
  UploadTask* upload_task =
      helper_->GetUploadTaskForDownload(download_task_.get());
  ASSERT_NE(nullptr, upload_task);
  EXPECT_EQ(identity, upload_task->GetIdentity());
  download_task_.reset();
  EXPECT_EQ(nullptr, helper_->GetUploadTaskForDownload(download_task_.get()));
}

// Tests that when `MaybeUploadDownloadToDrive` is called with `shouldProceed`
// as false, the download task is cancelled and the upload task is cleared.
TEST_F(DriveTabHelperTest,
       MaybeUploadDownloadToDriveCancelsTaskWhenShouldNotProceed) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);

  // Verify that an upload task was created.
  UploadTask* upload_task =
      helper_->GetUploadTaskForDownload(download_task_.get());
  ASSERT_NE(nullptr, upload_task);

  // Simulate a scan decision not to proceed.
  MaybeUploadDownloadToDrive(download_task_->GetWeakPtr(),
                             /*should_proceed=*/false);

  // The task should be cancelled.
  EXPECT_EQ(web::DownloadTask::State::kCancelled, download_task_->GetState());

  // The upload task should be cleared.
  EXPECT_EQ(nullptr, helper_->GetUploadTaskForDownload(download_task_.get()));
}

// Tests that when scanning is ENABLED and result is SUCCESS, the upload
// proceeds.
TEST_F(DriveTabHelperTest, ScanningSuccessStartsUpload) {
  EnableConnector();
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);

  // Start the task to set the response path.
  download_task_->Start(base::FilePath("/tmp/test"));

  UploadTask* upload_task =
      helper_->GetUploadTaskForDownload(download_task_.get());
  ASSERT_NE(nullptr, upload_task);

  enterprise_connectors::RequestHandlerResult result;
  result.final_result =
      enterprise_connectors::FinalContentAnalysisResult::SUCCESS;

  // Simulate completion of the download task.
  download_task_->SetDone(true);

  enterprise_connectors::HandleScanDecision(
      web_state_->GetWeakPtr(), enterprise_connectors::TriggerType::kSavePrompt,
      MakeMaybeUploadCallback(download_task_->GetWeakPtr()), result);

  // Upload should have started.
  EXPECT_EQ(UploadTask::State::kInProgress, upload_task->GetState());
}

// Tests that if the scanning decision is WARNING, a warning dialog is
// triggered.
TEST_F(DriveTabHelperTest, ScanningWarningTriggersDialog) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);

  enterprise_connectors::RequestHandlerResult result;
  result.final_result =
      enterprise_connectors::FinalContentAnalysisResult::WARNING;

  enterprise_connectors::HandleScanDecision(
      web_state_->GetWeakPtr(), enterprise_connectors::TriggerType::kSavePrompt,
      MakeMaybeUploadCallback(download_task_->GetWeakPtr()), result);

  // Warning dialog should be triggered.
  EXPECT_TRUE(fake_enterprise_commands_handler_->_callback);
}

// Tests that if the scanning decision is FAILURE (block), a snackbar is
// triggered and the task is cancelled.
TEST_F(DriveTabHelperTest, ScanningFailureTriggersSnackbarAndCancels) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);

  OCMExpect([mock_snackbar_handler_
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg any]]);

  enterprise_connectors::RequestHandlerResult result;
  result.final_result =
      enterprise_connectors::FinalContentAnalysisResult::FAILURE;

  enterprise_connectors::HandleScanDecision(
      web_state_->GetWeakPtr(), enterprise_connectors::TriggerType::kSavePrompt,
      MakeMaybeUploadCallback(download_task_->GetWeakPtr()), result);

  // Snackbar should be triggered.
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);

  // The task should be cancelled.
  EXPECT_EQ(web::DownloadTask::State::kCancelled, download_task_->GetState());

  // The upload task should be cleared.
  EXPECT_EQ(nullptr, helper_->GetUploadTaskForDownload(download_task_.get()));
}

// Tests that if the identity is removed from the device before calling
// `MaybeUploadDownloadToDrive`, the upload task fails.
TEST_F(DriveTabHelperTest, UploadFailsIfIdentityRemovedBeforeStart) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);

  UploadTask* upload_task =
      helper_->GetUploadTaskForDownload(download_task_.get());
  ASSERT_NE(nullptr, upload_task);
  EXPECT_EQ(UploadTask::State::kNotStarted, upload_task->GetState());

  // Remove the identity from the system identity manager.
  SystemIdentityManager* system_identity_manager =
      GetApplicationContext()->GetSystemIdentityManager();
  FakeSystemIdentityManager* fake_system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          system_identity_manager);
  fake_system_identity_manager->ForgetIdentityFromOtherApplication(identity);

  // Wait for the asynchronous forget operation in fake manager to complete.
  fake_system_identity_manager->WaitForServiceCallbacksToComplete();

  // Simulate completion of the download task (initializes
  // scanning_resources_).
  download_task_->SetDone(true);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return upload_task->GetState() == UploadTask::State::kFailedNotResumable;
  }));
}

// Tests that if the identity becomes restricted by
// `kRestrictAccountsToPatterns` before calling `MaybeUploadDownloadToDrive`,
// the upload task fails.
TEST_F(DriveTabHelperTest, UploadFailsIfIdentityRestrictedBeforeStart) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);

  UploadTask* upload_task =
      helper_->GetUploadTaskForDownload(download_task_.get());
  ASSERT_NE(nullptr, upload_task);
  EXPECT_EQ(UploadTask::State::kNotStarted, upload_task->GetState());

  // Restrict accounts so `identity` no longer matches.
  GetApplicationContext()->GetLocalState()->SetList(
      prefs::kRestrictAccountsToPatterns,
      base::ListValue().Append("*@restricted.com"));

  // Simulate completion of the download task (initializes
  // files_request_handler_).
  download_task_->SetDone(true);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return upload_task->GetState() == UploadTask::State::kFailedNotResumable;
  }));

  GetApplicationContext()->GetLocalState()->SetList(
      prefs::kRestrictAccountsToPatterns, base::ListValue());
}

// Tests that a pending non-blocking background DLP clone callback is safely
// ignored if the `DownloadTask` is destroyed before the clone finishes.
TEST_F(DriveTabHelperTest,
       NonBlockingScanCallbackIgnoredAfterDownloadDestroyed) {
  EnableNonBlockingConnector();
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("download.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "test content"));

  helper_->AddDownloadToSaveToDrive(download_task_.get(),
                                    [FakeSystemIdentity fakeIdentity1]);
  download_task_->Start(file_path);
  UploadTask* upload_task =
      helper_->GetUploadTaskForDownload(download_task_.get());
  ASSERT_NE(nullptr, upload_task);
  ASSERT_EQ(UploadTask::State::kNotStarted, upload_task->GetState());

  // Complete the download to trigger non-blocking ThreadPool file cloning.
  download_task_->SetDone(true);
  ASSERT_FALSE(has_scanning_resources());
  ASSERT_EQ(UploadTask::State::kNotStarted, upload_task->GetState());

  // Destroy the download task before the background clone callback runs.
  download_task_.reset();
  ASSERT_EQ(nullptr, helper_->GetUploadTaskForDownload(nullptr));

  // Wait until the ThreadPool clone reply finishes and registers the scanner
  // with `BackgroundCloudScannerManager` (which runs strictly after
  // `download_proceed`).
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return background_scanner_manager()->GetScannerCountForTesting() == 1u;
  }));

  EXPECT_EQ(nullptr, helper_->GetUploadTaskForDownload(nullptr));
}

// Tests that stale scan callbacks (e.g., from an active warning dialog or
// deferred warning teardown) are ignored after the download task is replaced or
// destroyed.
TEST_F(DriveTabHelperTest,
       StaleScanCallbackIgnoredAfterDownloadReplacedOrCleared) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  helper_->AddDownloadToSaveToDrive(download_task_.get(), identity);
  base::WeakPtr<web::DownloadTask> first_task_weak =
      download_task_->GetWeakPtr();

  // Replace with a second task while the first task is still alive.
  auto second_task =
      std::make_unique<web::FakeDownloadTask>(GURL(kTestUrl), kTestMimeType);
  second_task->SetWebState(web_state_);
  helper_->AddDownloadToSaveToDrive(second_task.get(), identity);
  UploadTask* second_upload_task =
      helper_->GetUploadTaskForDownload(second_task.get());
  ASSERT_NE(nullptr, second_upload_task);
  ASSERT_EQ(UploadTask::State::kNotStarted, second_upload_task->GetState());

  // Stale callbacks for the first task must not cancel or start the second.
  MaybeUploadDownloadToDrive(first_task_weak, /*should_proceed=*/false);
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, download_task_->GetState());
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, second_task->GetState());
  EXPECT_EQ(second_upload_task,
            helper_->GetUploadTaskForDownload(second_task.get()));

  MaybeUploadDownloadToDrive(first_task_weak, /*should_proceed=*/true);
  EXPECT_EQ(UploadTask::State::kNotStarted, second_upload_task->GetState());

  // Destroy both tasks and verify callbacks for an invalidated WeakPtr no-op.
  download_task_.reset();
  second_task.reset();
  ASSERT_FALSE(first_task_weak);
  MaybeUploadDownloadToDrive(first_task_weak, /*should_proceed=*/false);
  MaybeUploadDownloadToDrive(first_task_weak, /*should_proceed=*/true);
  EXPECT_EQ(nullptr, helper_->GetUploadTaskForDownload(nullptr));
}
