// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/download_manager_tab_helper.h"

#import <memory>

#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/callback.h"
#import "base/run_loop.h"
#import "base/scoped_observation.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/testing_pref_service.h"
#import "components/sync/test/test_sync_service.h"
#import "download_manager_tab_helper.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_service.h"
#import "ios/chrome/browser/download/model/download_directory_util.h"
#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"
#import "ios/chrome/browser/drive/model/drive_policy.h"
#import "ios/chrome/browser/drive/model/drive_tab_helper.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/fakes/fake_download_manager_tab_helper_delegate.h"
#import "ios/chrome/test/fakes/fake_enterprise_commands_handler.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/download/download_task_observer.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Test observer class to wait for download task destruction.
class TestDownloadTaskObserver : public web::DownloadTaskObserver {
 public:
  TestDownloadTaskObserver(web::DownloadTask* task, base::OnceClosure closure)
      : closure_(std::move(closure)) {
    task_observation_.Observe(task);
  }

  void OnDownloadDestroyed(web::DownloadTask* task) override {
    task_observation_.Reset();
    if (closure_) {
      std::move(closure_).Run();
    }
  }

 private:
  base::ScopedObservation<web::DownloadTask, web::DownloadTaskObserver>
      task_observation_{this};
  base::OnceClosure closure_;
};

namespace {
char kUrl[] = "https://test.test/";
const char kMimeType[] = "";
}  // namespace

// Test fixture for testing DownloadManagerTabHelper class.
class DownloadManagerTabHelperTest : public PlatformTest {
 protected:
  DownloadManagerTabHelperTest() {}

  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    test::SetDownloadsDirectoryForTesting(&temp_dir_.GetPath());

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    browser_ = std::make_unique<TestBrowser>(profile_.get());
    BrowserListFactory::GetForProfile(profile_.get())
        ->AddBrowser(browser_.get());

    fake_enterprise_commands_handler_ =
        [[FakeEnterpriseCommandsHandler alloc] init];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:fake_enterprise_commands_handler_
                     forProtocol:@protocol(EnterpriseCommands)];

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_ = web_state.get();
    web_state_->SetBrowserState(profile_.get());
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate(true));

    delegate_ = [[FakeDownloadManagerTabHelperDelegate alloc] init];
    DriveTabHelper::CreateForWebState(web_state_);
    DownloadManagerTabHelper::CreateForWebState(web_state_);
    DownloadManagerTabHelper::FromWebState(web_state_)->SetDelegate(delegate_);
  }

  void TearDown() override {
    test::SetDownloadsDirectoryForTesting(nullptr);
    PlatformTest::TearDown();
  }

  DownloadManagerTabHelper* tab_helper() {
    return DownloadManagerTabHelper::FromWebState(web_state_);
  }

  bool has_scanning_resources() { return !!tab_helper()->scanning_resources_; }

  void MaybeMoveDownloadToDownloadsDirectory(
      base::WeakPtr<web::DownloadTask> task,
      bool should_proceed) {
    tab_helper()->MaybeMoveDownloadToDownloadsDirectory(task, should_proceed);
  }

  void UseAvailableUserDocumentsPath(base::WeakPtr<web::DownloadTask> task,
                                     base::FilePath user_documents_path) {
    tab_helper()->UseAvailableUserDocumentsPath(std::move(task),
                                                std::move(user_documents_path));
  }

  void MoveToUserDocumentsIfFileExists(base::WeakPtr<web::DownloadTask> task,
                                       base::FilePath task_path,
                                       base::FilePath user_documents_path,
                                       bool file_exists) {
    tab_helper()->MoveToUserDocumentsIfFileExists(
        std::move(task), std::move(task_path), std::move(user_documents_path),
        file_exists);
  }

  void MoveComplete(base::WeakPtr<web::DownloadTask> task,
                    bool move_completed,
                    const std::string& download_id,
                    const base::FilePath& source_path,
                    const base::FilePath& final_path) {
    tab_helper()->MoveComplete(std::move(task), move_completed, download_id,
                               source_path, final_path);
  }

  // Flushes pending `ThreadPool` tasks and main-sequence replies across two
  // waves to drain chained file operations (e.g., `CheckFileExists()` ->
  // `MoveDownloadFile()` -> `MoveComplete()`).
  void FlushPendingTasks() {
    constexpr int kAsyncTaskWaves = 2;
    for (int wave = 0; wave < kAsyncTaskWaves; ++wave) {
      base::ThreadPoolInstance::Get()->FlushForTesting();
      base::RunLoop run_loop;
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  // Writes a dummy downloaded source file in `temp_dir_` and starts `task` with
  // that response path so the file-move pipeline can complete on disk.
  void StartTaskWithTempSourceFile(web::FakeDownloadTask* task,
                                   const char* filename = "source.txt") {
    base::FilePath source_path = temp_dir_.GetPath().Append(filename);
    ASSERT_TRUE(base::WriteFile(source_path, "test"));
    task->Start(source_path);
  }

  // Creates a fake download task associated with `web_state_`.
  std::unique_ptr<web::FakeDownloadTask> CreateFakeDownloadTask(
      const GURL& original_url,
      const std::string& mime_type) {
    auto task =
        std::make_unique<web::FakeDownloadTask>(original_url, mime_type);
    task->SetWebState(web_state_);
    return task;
  }

  // Set up download restrictions.
  void SetUpDownloadRestrictions() {
    PrefService* pref_service = profile_.get()->GetPrefs();
    pref_service->SetInteger(
        policy::policy_prefs::kDownloadRestrictions,
        static_cast<int>(policy::DownloadRestriction::ALL_FILES));
    pref_service->SetInteger(
        prefs::kIosSaveToDriveDownloadManagerPolicySettings,
        static_cast<int>(SaveToDrivePolicySettings::kDisabled));
  }

  // Fake a sign in.
  void SignIn() {
    FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(fake_identity);
    AuthenticationService* auth_service =
        AuthenticationServiceFactory::GetForProfile(profile_.get());
    auth_service->SignIn(fake_identity,
                         signin_metrics::AccessPoint::kStartPage);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  raw_ptr<AuthenticationService> auth_service_ = nullptr;
  FakeSystemIdentity* fake_identity_ = nullptr;
  FakeDownloadManagerTabHelperDelegate* delegate_;
  FakeEnterpriseCommandsHandler* fake_enterprise_commands_handler_;
};

// Tests that created download has NotStarted state for visible web state.
TEST_F(DownloadManagerTabHelperTest, DownloadCreationForVisibleWebState) {
  web_state_->WasShown();
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);

  tab_helper()->SetCurrentDownload(std::move(task));

  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, *delegate_.state);
}

// Tests creating a second download after the first download is completed.
TEST_F(DownloadManagerTabHelperTest, DownloadAcceptationOnceCompleted) {
  web_state_->WasShown();
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  task->SetDone(true);
  tab_helper()->SetCurrentDownload(std::move(task));
  EXPECT_EQ(web::DownloadTask::State::kComplete, *delegate_.state);

  auto task2 = CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  task2->SetWebState(web_state_.get());
  tab_helper()->SetCurrentDownload(std::move(task2));

  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, *delegate_.state);
}

// Tests creating the second download while the first download is still in
// progress. Second download will be rejected by the delegate.
TEST_F(DownloadManagerTabHelperTest, DownloadRejectionViaDelegate) {
  web_state_->WasShown();
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  tab_helper()->SetCurrentDownload(std::move(task));

  auto task2 = CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  const web::FakeDownloadTask* task2_ptr = task2.get();
  tab_helper()->SetCurrentDownload(std::move(task2));

  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(task2_ptr, delegate_.decidingPolicyForDownload);

  // Ask the delegate to discard the new download.
  BOOL discarded = [delegate_ decidePolicy:kNewDownloadPolicyDiscard];
  ASSERT_TRUE(discarded);
}

// Tests creating the second download while the first download is still in
// progress. Second download will be acccepted by the delegate.
TEST_F(DownloadManagerTabHelperTest, DownloadReplacingViaDelegate) {
  web_state_->WasShown();
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  tab_helper()->SetCurrentDownload(std::move(task));

  auto task2 = CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  const web::FakeDownloadTask* task2_ptr = task2.get();
  tab_helper()->SetCurrentDownload(std::move(task2));

  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(task2_ptr, delegate_.decidingPolicyForDownload);

  // Ask the delegate to replace the new download.
  BOOL replaced = [delegate_ decidePolicy:kNewDownloadPolicyReplace];
  ASSERT_TRUE(replaced);

  // The state of a new download task is kNotStarted.
  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, *delegate_.state);
}

// Tests that created download has null state for hidden web state.
TEST_F(DownloadManagerTabHelperTest, DownloadCreationForHiddenWebState) {
  web_state_->WasHidden();
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);

  tab_helper()->SetCurrentDownload(std::move(task));

  ASSERT_FALSE(delegate_.state);
}

// Tests hiding and showing WebState.
TEST_F(DownloadManagerTabHelperTest, HideAndShowWebState) {
  web_state_->WasShown();
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  tab_helper()->SetCurrentDownload(std::move(task));
  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, *delegate_.state);

  web_state_->WasHidden();
  EXPECT_FALSE(delegate_.state);

  web_state_->WasShown();
  ASSERT_TRUE(delegate_.state);
  EXPECT_EQ(web::DownloadTask::State::kNotStarted, *delegate_.state);
}

// Tests that has_download_task() returns correct result.
TEST_F(DownloadManagerTabHelperTest, HasDownloadTask) {
  ASSERT_FALSE(delegate_.state);
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);

  web::FakeDownloadTask* task_ptr = task.get();
  ASSERT_FALSE(tab_helper()->has_download_task());
  tab_helper()->SetCurrentDownload(std::move(task));
  task_ptr->Start(base::FilePath());
  ASSERT_TRUE(tab_helper()->has_download_task());

  base::RunLoop run_loop;
  TestDownloadTaskObserver observer(task_ptr, run_loop.QuitClosure());
  task_ptr->Cancel();
  run_loop.Run();

  EXPECT_FALSE(tab_helper()->has_download_task());
}

// Tests that after a download task is complete, it finishes by moving the file.
// This verifies that when the feature is disabled, the scan result is SUCCESS
// and it proceeds without a warning dialog.
TEST_F(DownloadManagerTabHelperTest, DownloadCompleteProceeds) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  task_ptr->SetIdentifier(@"test_id");
  task_ptr->SetGeneratedFileName(base::FilePath("test.txt"));
  ASSERT_NO_FATAL_FAILURE(StartTaskWithTempSourceFile(task_ptr));
  tab_helper()->SetCurrentDownload(std::move(task));

  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());
  task_ptr->SetDone(true);

  // Wait for the task to finish (moving the file).
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_helper()->GetDownloadTaskFinalFilePath().empty(); }));
  EXPECT_FALSE(fake_enterprise_commands_handler_->_callback);
}

// Tests that if a download is being saved to Drive, the scanning is NOT
// triggered in OnDownloadUpdated.
TEST_F(DownloadManagerTabHelperTest, DownloadCompleteSavedToDriveDoesNotMove) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  task_ptr->SetIdentifier(@"test_id");
  task_ptr->SetGeneratedFileName(base::FilePath("test.txt"));

  // Add download to Drive.
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  DriveTabHelper::FromWebState(web_state_)
      ->AddDownloadToSaveToDrive(task_ptr, identity);
  tab_helper()->SetCurrentDownload(std::move(task));
  task_ptr->SetDone(true);

  // Verify that scanning didn't trigger and move the file.
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());
}

// Tests that when scanning is ENABLED and no policy
// is set, the scan result will be SUCCESS and the download proceeds,
TEST_F(DownloadManagerTabHelperTest,
       DownloadCompleteWithScanningEnabledProceeds) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  task_ptr->SetIdentifier(@"test_id");
  task_ptr->SetGeneratedFileName(base::FilePath("test.txt"));
  ASSERT_NO_FATAL_FAILURE(StartTaskWithTempSourceFile(task_ptr));
  tab_helper()->SetCurrentDownload(std::move(task));
  task_ptr->SetDone(true);

  // It should move the file because the scan results in SUCCESS (no policy
  // set).
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_helper()->GetDownloadTaskFinalFilePath().empty(); }));
}

// Tests that enterprise scanning resources (scanning_resources_) are correctly
// cleared after a download completes or is replaced.
TEST_F(DownloadManagerTabHelperTest, EnterpriseMetadataCleanup) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  task_ptr->SetIdentifier(@"test_id");
  task_ptr->SetGeneratedFileName(base::FilePath("test.txt"));
  ASSERT_NO_FATAL_FAILURE(StartTaskWithTempSourceFile(task_ptr));
  tab_helper()->SetCurrentDownload(std::move(task));

  // Scanning should NOT be triggered yet.
  EXPECT_FALSE(has_scanning_resources());

  task_ptr->SetDone(true);

  // Scanning triggers. Since no policy is set, it might complete immediately or
  // asynchronously. In our case, it should complete quickly.
  // Wait for the final path to be set, which happens after scanning.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_helper()->GetDownloadTaskFinalFilePath().empty(); }));

  // After completion, resources should be cleared.
  EXPECT_FALSE(has_scanning_resources());

  // Now test that replacing a download also clears resources (if it was somehow
  // set).
  auto task2 = CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  tab_helper()->SetCurrentDownload(std::move(task2));
  EXPECT_FALSE(has_scanning_resources());
}

// Tests that when a download task is complete, the tab helper notifies the
// delegate about state updates and correctly reports `IsScannerProcessing()`.
TEST_F(DownloadManagerTabHelperTest, DownloadCompleteNotifiesDelegate) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  task_ptr->SetIdentifier(@"test_id");
  task_ptr->SetGeneratedFileName(base::FilePath("test.txt"));

  // Create a dummy source file and start the task to set the response path.
  base::FilePath source_path = temp_dir_.GetPath().Append("source.txt");
  ASSERT_TRUE(base::WriteFile(source_path, "test"));
  task_ptr->Start(source_path);

  tab_helper()->SetCurrentDownload(std::move(task));

  NSInteger initial_update_call_count = delegate_.updateCallCount;

  task_ptr->SetDone(true);

  // IsScannerProcessing should be true while scanning (or moving).
  // Note: Since scanning is disabled, it might be very fast.
  // But MaybeMoveDownloadToDownloadsDirectory is called.

  // Wait for the task to finish (moving the file).
  // Delegate should be notified at least twice:
  // 1. After scan finishes (MaybeMoveDownloadToDownloadsDirectory).
  // 2. After move finishes (MoveComplete).
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return delegate_.updateCallCount >= initial_update_call_count + 2;
  }));

  EXPECT_FALSE(tab_helper()->IsScannerProcessing());
}

// Tests that a scan completion callback bound to a previous download is ignored
// once that download has been replaced by a new one.
TEST_F(DownloadManagerTabHelperTest,
       StaleScanCallbackIgnoredAfterDownloadReplaced) {
  web_state_->WasShown();

  // Set the first download as the current task.
  std::unique_ptr<web::FakeDownloadTask> first_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  first_task->SetDone(true);
  base::WeakPtr<web::DownloadTask> first_task_weak = first_task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(first_task));

  // Replace the first download with a second one.
  std::unique_ptr<web::FakeDownloadTask> second_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* second_task_ptr = second_task.get();
  second_task_ptr->SetIdentifier(@"second_id");
  second_task_ptr->SetGeneratedFileName(base::FilePath("second.txt"));
  tab_helper()->SetCurrentDownload(std::move(second_task));
  ASSERT_EQ(second_task_ptr, tab_helper()->GetActiveDownloadTask());
  ASSERT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  // Simulate the scan completion callback for the first download arriving with
  // `shouldProceed` set to true. The second download must not be affected.
  MaybeMoveDownloadToDownloadsDirectory(first_task_weak, true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return tab_helper()->GetDownloadTaskFinalFilePath().empty() &&
           tab_helper()->GetActiveDownloadTask() == second_task_ptr;
  }));
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());
  EXPECT_EQ(second_task_ptr, tab_helper()->GetActiveDownloadTask());

  // Simulate the scan completion callback for the first download arriving with
  // `shouldProceed` set to false. The second download must not be cleaned up.
  MaybeMoveDownloadToDownloadsDirectory(first_task_weak, false);
  EXPECT_EQ(second_task_ptr, tab_helper()->GetActiveDownloadTask());
}

// Tests that a scan completion callback bound to a previous download is ignored
// once the current download has been cleared.
TEST_F(DownloadManagerTabHelperTest,
       StaleScanCallbackIgnoredAfterDownloadCleared) {
  web_state_->WasShown();

  // Set a download as the current task.
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  task->SetDone(true);
  base::WeakPtr<web::DownloadTask> task_weak = task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(task));

  // Clear the current download.
  tab_helper()->CleanupCurrentDownload();
  ASSERT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());

  // Simulate the scan completion callback arriving with `shouldProceed` set to
  // true. It must be ignored and not cause crashes or unexpected state.
  MaybeMoveDownloadToDownloadsDirectory(task_weak, true);
  EXPECT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  // Simulate the scan completion callback arriving with `shouldProceed` set to
  // false. It must be ignored.
  MaybeMoveDownloadToDownloadsDirectory(task_weak, false);
  EXPECT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());
}

// Tests that a kNotStarted download task is cleaned up when a committed
// cross-document navigation finishes on a visible tab.
TEST_F(DownloadManagerTabHelperTest,
       NotStartedDownloadCleanedUpOnCommittedCrossDocumentNavigation) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(task));
  ASSERT_TRUE(tab_helper()->has_download_task());
  ASSERT_EQ(weak_task.get(), delegate_.currentDownloadTask);

  DispatchCommittedCrossDocumentNavigationFinished(web_state_);

  EXPECT_FALSE(tab_helper()->has_download_task());
  EXPECT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(nullptr, delegate_.currentDownloadTask);
  EXPECT_FALSE(weak_task);
}

// Tests that a kNotStarted download task is cleaned up on a committed
// cross-document navigation even when the tab is hidden, and is not shown when
// the tab later becomes visible.
TEST_F(
    DownloadManagerTabHelperTest,
    NotStartedDownloadCleanedUpWhenHiddenOnCommittedCrossDocumentNavigation) {
  web_state_->WasHidden();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(task));
  ASSERT_TRUE(tab_helper()->has_download_task());
  ASSERT_EQ(nullptr, delegate_.currentDownloadTask);

  DispatchCommittedCrossDocumentNavigationFinished(web_state_);

  EXPECT_FALSE(tab_helper()->has_download_task());
  EXPECT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_FALSE(weak_task);

  web_state_->WasShown();
  EXPECT_EQ(nullptr, delegate_.currentDownloadTask);
  EXPECT_FALSE(delegate_.state);
}

// Tests that a kNotStarted download task is retained on committed same-document
// and uncommitted cross-document navigations.
TEST_F(DownloadManagerTabHelperTest,
       NotStartedDownloadRetainedOnSameDocumentAndUncommittedNavigation) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(task));
  ASSERT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());

  DispatchCommittedSameDocumentNavigationFinished(web_state_);
  EXPECT_TRUE(tab_helper()->has_download_task());
  EXPECT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(task_ptr, delegate_.currentDownloadTask);
  EXPECT_TRUE(weak_task);

  DispatchUncommittedCrossDocumentNavigationFinished(web_state_);
  EXPECT_TRUE(tab_helper()->has_download_task());
  EXPECT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(task_ptr, delegate_.currentDownloadTask);
  EXPECT_TRUE(weak_task);
}

// Tests that a kInProgress download task is retained when a committed
// cross-document navigation finishes.
TEST_F(DownloadManagerTabHelperTest,
       InProgressDownloadRetainedOnCommittedCrossDocumentNavigation) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->SetCurrentDownload(std::move(task));
  task_ptr->Start(base::FilePath());
  ASSERT_EQ(web::DownloadTask::State::kInProgress, task_ptr->GetState());

  DispatchCommittedCrossDocumentNavigationFinished(web_state_);

  EXPECT_TRUE(tab_helper()->has_download_task());
  EXPECT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(task_ptr, delegate_.currentDownloadTask);
  EXPECT_EQ(web::DownloadTask::State::kInProgress, task_ptr->GetState());
}

// Tests that a kComplete download task is retained when a committed
// cross-document navigation finishes.
TEST_F(DownloadManagerTabHelperTest,
       CompleteDownloadRetainedOnCommittedCrossDocumentNavigation) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  task_ptr->SetIdentifier(@"test_id");
  task_ptr->SetGeneratedFileName(base::FilePath("test.txt"));
  ASSERT_NO_FATAL_FAILURE(StartTaskWithTempSourceFile(task_ptr));
  tab_helper()->SetCurrentDownload(std::move(task));
  task_ptr->SetDone(true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_helper()->GetDownloadTaskFinalFilePath().empty(); }));

  DispatchCommittedCrossDocumentNavigationFinished(web_state_);

  EXPECT_TRUE(tab_helper()->has_download_task());
  EXPECT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(task_ptr, delegate_.currentDownloadTask);
  EXPECT_EQ(web::DownloadTask::State::kComplete, task_ptr->GetState());
}

// Tests that failed download tasks are retained when a committed
// cross-document navigation finishes.
TEST_F(DownloadManagerTabHelperTest,
       FailedDownloadRetainedOnCommittedCrossDocumentNavigation) {
  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->SetCurrentDownload(std::move(task));

  task_ptr->SetState(web::DownloadTask::State::kFailed);
  DispatchCommittedCrossDocumentNavigationFinished(web_state_);
  EXPECT_TRUE(tab_helper()->has_download_task());
  EXPECT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(task_ptr, delegate_.currentDownloadTask);

  task_ptr->SetState(web::DownloadTask::State::kFailedNotResumable);
  DispatchCommittedCrossDocumentNavigationFinished(web_state_);
  EXPECT_TRUE(tab_helper()->has_download_task());
  EXPECT_EQ(task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_EQ(task_ptr, delegate_.currentDownloadTask);
}

// Tests that file-move pipeline callbacks bound to a previous or unrelated
// download are ignored once the current download has been replaced.
TEST_F(DownloadManagerTabHelperTest,
       StaleMoveCallbacksIgnoredAfterDownloadReplaced) {
  web_state_->WasShown();

  std::unique_ptr<web::FakeDownloadTask> first_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  first_task->SetDone(true);
  base::WeakPtr<web::DownloadTask> first_task_weak = first_task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(first_task));

  std::unique_ptr<web::FakeDownloadTask> second_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* second_task_ptr = second_task.get();
  second_task_ptr->SetIdentifier(@"second_id");
  second_task_ptr->SetGeneratedFileName(base::FilePath("second.txt"));
  tab_helper()->SetCurrentDownload(std::move(second_task));
  ASSERT_FALSE(first_task_weak);
  ASSERT_EQ(second_task_ptr, tab_helper()->GetActiveDownloadTask());
  ASSERT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  // Also keep a live task that does not match `task_` to exercise the pointer
  // identity check when the WeakPtr is still valid.
  std::unique_ptr<web::FakeDownloadTask> other_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  base::WeakPtr<web::DownloadTask> other_task_weak = other_task->GetWeakPtr();
  ASSERT_TRUE(other_task_weak);

  base::FilePath source_path = temp_dir_.GetPath().Append("stale_source.txt");
  base::FilePath stale_final_path =
      temp_dir_.GetPath().Append("stale_final.txt");
  ASSERT_TRUE(base::WriteFile(source_path, "stale_content"));

  NSInteger initial_update_call_count = delegate_.updateCallCount;

  // Destroyed previous task.
  UseAvailableUserDocumentsPath(first_task_weak, stale_final_path);
  MoveToUserDocumentsIfFileExists(first_task_weak, source_path,
                                  stale_final_path, /*file_exists=*/true);
  MoveComplete(first_task_weak, /*move_completed=*/true, "first_id",
               source_path, stale_final_path);

  // Live non-matching task.
  UseAvailableUserDocumentsPath(other_task_weak, stale_final_path);
  MoveToUserDocumentsIfFileExists(other_task_weak, source_path,
                                  stale_final_path, /*file_exists=*/true);
  MoveComplete(other_task_weak, /*move_completed=*/true, "other_id",
               source_path, stale_final_path);

  FlushPendingTasks();

  EXPECT_EQ(second_task_ptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());
  EXPECT_EQ(initial_update_call_count, delegate_.updateCallCount);
  EXPECT_TRUE(base::PathExists(source_path));
  EXPECT_FALSE(base::PathExists(stale_final_path));
}

// Tests that file-move pipeline callbacks bound to a previous or unrelated
// download are ignored once the current download has been cleared.
TEST_F(DownloadManagerTabHelperTest,
       StaleMoveCallbacksIgnoredAfterDownloadCleared) {
  web_state_->WasShown();

  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  task->SetDone(true);
  base::WeakPtr<web::DownloadTask> task_weak = task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(task));

  tab_helper()->CleanupCurrentDownload();
  ASSERT_FALSE(task_weak);
  ASSERT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());

  std::unique_ptr<web::FakeDownloadTask> other_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  base::WeakPtr<web::DownloadTask> other_task_weak = other_task->GetWeakPtr();
  ASSERT_TRUE(other_task_weak);

  base::FilePath source_path = temp_dir_.GetPath().Append("stale_source.txt");
  base::FilePath stale_final_path =
      temp_dir_.GetPath().Append("stale_final.txt");
  ASSERT_TRUE(base::WriteFile(source_path, "stale_content"));

  NSInteger initial_update_call_count = delegate_.updateCallCount;

  // Destroyed previous task.
  UseAvailableUserDocumentsPath(task_weak, stale_final_path);
  MoveToUserDocumentsIfFileExists(task_weak, source_path, stale_final_path,
                                  /*file_exists=*/true);
  MoveComplete(task_weak, /*move_completed=*/true, "first_id", source_path,
               stale_final_path);

  // Live non-matching task.
  UseAvailableUserDocumentsPath(other_task_weak, stale_final_path);
  MoveToUserDocumentsIfFileExists(other_task_weak, source_path,
                                  stale_final_path, /*file_exists=*/true);
  MoveComplete(other_task_weak, /*move_completed=*/true, "other_id",
               source_path, stale_final_path);

  FlushPendingTasks();

  EXPECT_EQ(nullptr, tab_helper()->GetActiveDownloadTask());
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());
  EXPECT_EQ(initial_update_call_count, delegate_.updateCallCount);
  EXPECT_TRUE(base::PathExists(source_path));
  EXPECT_FALSE(base::PathExists(stale_final_path));
}

// Tests that when another download task is already tracked by
// `AutoDeletionService`, completing and moving a second download does not
// overwrite the tracked task's path or schedule the second file for deletion.
TEST_F(DownloadManagerTabHelperTest,
       DroppedDownloadDoesNotOverwriteTrackedAutoDeletionPath) {
  scoped_feature_list_.InitAndEnableFeature(
      kDownloadAutoDeletionFeatureEnabled);
  PrefService* local_state = GetApplicationContext()->GetLocalState();
  local_state->SetBoolean(prefs::kDownloadAutoDeletionEnabled, true);

  std::unique_ptr<web::FakeDownloadTask> first_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  auto_deletion::AutoDeletionService* service =
      GetApplicationContext()->GetAutoDeletionService();
  service->SetDownloadTask(first_task.get());
  service->SetEnrollmentStatus(
      first_task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  first_task->SetState(web::DownloadTask::State::kComplete);

  web_state_->WasShown();
  std::unique_ptr<web::FakeDownloadTask> second_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  web::FakeDownloadTask* second_task_ptr = second_task.get();
  second_task_ptr->SetIdentifier(@"second_id");
  second_task_ptr->SetGeneratedFileName(base::FilePath("second.txt"));

  base::FilePath source_path = temp_dir_.GetPath().Append("source_second.txt");
  ASSERT_TRUE(base::WriteFile(source_path, "second_content"));
  second_task_ptr->Start(source_path);

  tab_helper()->SetCurrentDownload(std::move(second_task));
  EXPECT_TRUE(service->IsTrackingTask(first_task.get()));
  EXPECT_FALSE(service->IsTrackingTask(second_task_ptr));

  NSInteger initial_update_call_count = delegate_.updateCallCount;
  second_task_ptr->SetDone(true);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return delegate_.updateCallCount >= initial_update_call_count + 2;
  }));
  FlushPendingTasks();

  EXPECT_TRUE(
      local_state->GetList(prefs::kDownloadAutoDeletionScheduledFiles).empty());
  EXPECT_TRUE(service->IsTrackingTask(first_task.get()));
}

// Tests that `GetDownloadTaskFinalFilePath()` stays empty initially, across
// pre-move candidate resolution and stale `MoveComplete()` callbacks, is set
// only when `MoveComplete()` succeeds for the active task, and is cleared by
// `CleanupCurrentDownload()`.
TEST_F(DownloadManagerTabHelperTest,
       GetDownloadTaskFinalFilePathTracksConfirmedMoveOnly) {
  web_state_->WasShown();
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  std::unique_ptr<web::FakeDownloadTask> first_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  first_task->SetDone(true);
  base::WeakPtr<web::DownloadTask> first_task_weak = first_task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(first_task));

  std::unique_ptr<web::FakeDownloadTask> task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  base::WeakPtr<web::DownloadTask> task_weak = task->GetWeakPtr();
  tab_helper()->SetCurrentDownload(std::move(task));
  ASSERT_FALSE(first_task_weak);
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  const base::FilePath source_path = temp_dir_.GetPath().Append("source.txt");
  const base::FilePath candidate_path =
      temp_dir_.GetPath().Append("candidate.txt");
  const base::FilePath stale_path = temp_dir_.GetPath().Append("stale.txt");
  const base::FilePath final_path = temp_dir_.GetPath().Append("final.txt");

  // Resolving a pre-move candidate path must not populate
  // `GetDownloadTaskFinalFilePath()` before `MoveComplete()` succeeds.
  UseAvailableUserDocumentsPath(task_weak, candidate_path);
  FlushPendingTasks();
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  // Stale `MoveComplete()` callbacks for destroyed or non-matching tasks are
  // ignored.
  std::unique_ptr<web::FakeDownloadTask> other_task =
      CreateFakeDownloadTask(GURL(kUrl), kMimeType);
  MoveComplete(first_task_weak, /*move_completed=*/true, "first_id",
               source_path, stale_path);
  MoveComplete(other_task->GetWeakPtr(), /*move_completed=*/true, "other_id",
               source_path, stale_path);
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());

  // Successful `MoveComplete()` for the active task records `final_path`.
  MoveComplete(task_weak, /*move_completed=*/true, "test_id", source_path,
               final_path);
  EXPECT_EQ(final_path, tab_helper()->GetDownloadTaskFinalFilePath());

  // Cleaning up the current download clears the confirmed final path.
  tab_helper()->CleanupCurrentDownload();
  EXPECT_TRUE(tab_helper()->GetDownloadTaskFinalFilePath().empty());
}
