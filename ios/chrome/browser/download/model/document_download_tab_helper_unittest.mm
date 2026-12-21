// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/document_download_tab_helper.h"

#import "base/files/file_path.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/testing_pref_service.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/download/model/browser_download_service_factory.h"
#import "ios/chrome/browser/download/model/document_download_tab_helper_metrics.h"
#import "ios/chrome/browser/download/model/download_manager_tab_helper.h"
#import "ios/chrome/browser/download/model/download_mimetype_util.h"
#import "ios/chrome/browser/drive/model/drive_policy.h"
#import "ios/chrome/browser/drive/model/drive_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/fakes/fake_download_manager_tab_helper_delegate.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/download/download_controller.h"
#import "ios/web/public/test/fakes/fake_download_controller_delegate.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/task_observer_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/http/http_response_headers.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/gtest_support.h"

// Test fixture for testing DocumentDownloadTabHelperTest class.
class DocumentDownloadTabHelperTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        BrowserDownloadServiceFactory::GetInstance(),
        BrowserDownloadServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();

    download_manager_delegate_ =
        [[FakeDownloadManagerTabHelperDelegate alloc] init];
    DownloadManagerTabHelper::CreateForWebState(&web_state_);
    DownloadManagerTabHelper::FromWebState(&web_state_)
        ->SetDelegate(download_manager_delegate_);

    DocumentDownloadTabHelper::CreateForWebState(&web_state_);
    DriveTabHelper::CreateForWebState(&web_state_);
    web_state_.SetBrowserState(profile_.get());
    web_state_.WasShown();
  }

  // Starts an active download task, loads a PDF document so the tab helper
  // waits on that task, and destroys the task to queue
  // `OnPreviousTaskDeleted()`.
  void QueuePreviousTaskDeletion() {
    DownloadManagerTabHelper* download_manager =
        DownloadManagerTabHelper::FromWebState(&web_state_);
    auto previous_task = std::make_unique<web::FakeDownloadTask>(
        GURL("https://foo.bar"), "text/html");
    download_manager->SetCurrentDownload(std::move(previous_task));

    web_state_.SetContentsMimeType("application/pdf");
    web_state_.SetCurrentURL(GURL("https://foo.test/first.pdf"));
    web_state_.SetContentIsHTML(false);
    web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

    download_manager->SetCurrentDownload(nullptr);
  }

  // ScopedTestingLocalState needed for the authentication service.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeDownloadManagerTabHelperDelegate* download_manager_delegate_;
  web::FakeWebState web_state_;
};

// Tests that loading a PDF will trigger a download task.
TEST_F(DocumentDownloadTabHelperTest, DownloadPDF) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_NE(nullptr, download_manager_delegate_.state);

  web::FakeNavigationContext context;
  web_state_.OnNavigationStarted(&context);
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadMimeType,
      DownloadMimeTypeResult::AdobePortableDocumentFormat, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadSizeInMB, 0, 1);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kNoConflict, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadStateAtNavigation,
                                      DocumentDownloadState::kNotStarted, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadFinalState,
                                      DocumentDownloadState::kNotStarted, 1);
}

// Tests that loading a PDF will not trigger a download task when download
// restriction is enabled.
TEST_F(DocumentDownloadTabHelperTest,
       NoDownloadPDFWhenDownloadRestrictionEnabled) {
  PrefService* pref_service = profile_->GetPrefs();
  pref_service->SetInteger(
      policy::policy_prefs::kDownloadRestrictions,
      static_cast<int>(policy::DownloadRestriction::ALL_FILES));
  pref_service->SetInteger(
      prefs::kIosSaveToDriveDownloadManagerPolicySettings,
      static_cast<int>(SaveToDrivePolicySettings::kDisabled));
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(nullptr, download_manager_delegate_.state);

  web::FakeNavigationContext context;
  web_state_.OnNavigationStarted(&context);

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadMimeType,
      DownloadMimeTypeResult::AdobePortableDocumentFormat, 0);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadSizeInMB, 0, 0);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kNoConflict, 0);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadStateAtNavigation,
                                      DocumentDownloadState::kNotStarted, 0);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadFinalState,
                                      DocumentDownloadState::kNotStarted, 0);
}

// Tests that loading an HTML page will not trigger a download task.
TEST_F(DocumentDownloadTabHelperTest, NoPDFNoDownload) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("text/html");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(true);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(nullptr, download_manager_delegate_.state);
  web::FakeNavigationContext context;
  web_state_.OnNavigationStarted(&context);
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadMimeType, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadSizeInMB, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadConflictResolution, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadStateAtNavigation, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadFinalState, 0);
}

// Tests that loading a video page will not trigger a download task.
TEST_F(DocumentDownloadTabHelperTest, VideoNoDownload) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("video/mp4");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(nullptr, download_manager_delegate_.state);

  web::FakeNavigationContext context;
  web_state_.OnNavigationStarted(&context);
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadMimeType, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadSizeInMB, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadConflictResolution, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadStateAtNavigation, 0);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadFinalState, 0);
}

// Tests that loading an audio file will not trigger a download task.
TEST_F(DocumentDownloadTabHelperTest, AudioDownload) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("audio/mpeg");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_NE(nullptr, download_manager_delegate_.state);

  web::FakeNavigationContext context;
  web_state_.OnNavigationStarted(&context);
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadMimeType,
                                      DownloadMimeTypeResult::MP3Audio, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadSizeInMB, 0, 1);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kNoConflict, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadStateAtNavigation,
                                      DocumentDownloadState::kNotStarted, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadFinalState,
                                      DocumentDownloadState::kNotStarted, 1);
}

// Tests that Content-Length is parsed correctly.
TEST_F(DocumentDownloadTabHelperTest, ContentLengthParsing) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\r\n"
      "Content-Length: 12345678\r\n\r\n"));
  web_state_.OnNavigationFinished(&context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_NE(nullptr, download_manager_delegate_.state);
  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(12345678,
            download_manager_delegate_.currentDownloadTask->GetTotalBytes());

  web::FakeNavigationContext new_navigation_context;
  web_state_.OnNavigationStarted(&new_navigation_context);
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadMimeType,
      DownloadMimeTypeResult::AdobePortableDocumentFormat, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadSizeInMB,
                                      12345678 / 1024 / 1024, 1);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kNoConflict, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadStateAtNavigation,
                                      DocumentDownloadState::kNotStarted, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadFinalState,
                                      DocumentDownloadState::kNotStarted, 1);
}

// Tests that default content length is -1.
TEST_F(DocumentDownloadTabHelperTest, NoContentLengthParsing) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetResponseHeaders(
      net::HttpResponseHeaders::TryToCreate("HTTP/1.1 200 OK\r\n"
                                            "Accept-Language: en\r\n\r\n"));
  web_state_.OnNavigationFinished(&context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_NE(nullptr, download_manager_delegate_.state);
  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(-1,
            download_manager_delegate_.currentDownloadTask->GetTotalBytes());

  web::FakeNavigationContext new_navigation_context;
  web_state_.OnNavigationStarted(&new_navigation_context);
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadSizeInMB, 0, 1);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadMimeType,
      DownloadMimeTypeResult::AdobePortableDocumentFormat, 1);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kNoConflict, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadStateAtNavigation,
                                      DocumentDownloadState::kNotStarted, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadFinalState,
                                      DocumentDownloadState::kNotStarted, 1);
}

// Tests that Content-Disposition is preserved for inline PDF downloads even
// when Content-Length is absent.
TEST_F(DocumentDownloadTabHelperTest, ContentDispositionParsing) {
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test/files/abc123xyz"));
  web_state_.SetContentIsHTML(false);
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\r\n"
      "Content-Disposition: inline; filename=\"document.pdf\"\r\n\r\n"));
  web_state_.OnNavigationFinished(&context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(-1,
            download_manager_delegate_.currentDownloadTask->GetTotalBytes());
  EXPECT_EQ(
      "inline; filename=\"document.pdf\"",
      download_manager_delegate_.currentDownloadTask->GetContentDisposition());
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("document.pdf")),
            download_manager_delegate_.currentDownloadTask->GenerateFileName());
}

// Tests that both Content-Disposition and Content-Length are parsed when
// present together.
TEST_F(DocumentDownloadTabHelperTest,
       ContentDispositionAndContentLengthParsing) {
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test/files/abc123xyz"));
  web_state_.SetContentIsHTML(false);
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\r\n"
      "Content-Length: 12345678\r\n"
      "Content-Disposition: inline; filename=\"document.pdf\"\r\n\r\n"));
  web_state_.OnNavigationFinished(&context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(12345678,
            download_manager_delegate_.currentDownloadTask->GetTotalBytes());
  EXPECT_EQ(
      "inline; filename=\"document.pdf\"",
      download_manager_delegate_.currentDownloadTask->GetContentDisposition());
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("document.pdf")),
            download_manager_delegate_.currentDownloadTask->GenerateFileName());
}

// Tests that Content-Disposition is reset on subsequent navigations so a
// previous document's filename is not reused.
TEST_F(DocumentDownloadTabHelperTest, ContentDispositionClearedOnNavigation) {
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test/files/abc123xyz"));
  web_state_.SetContentIsHTML(false);
  web::FakeNavigationContext first_context;
  first_context.SetHasCommitted(true);
  first_context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\r\n"
      "Content-Disposition: inline; filename=\"document.pdf\"\r\n\r\n"));
  web_state_.OnNavigationFinished(&first_context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("document.pdf")),
            download_manager_delegate_.currentDownloadTask->GenerateFileName());

  web::FakeNavigationContext second_context;
  second_context.SetHasCommitted(true);
  web_state_.OnNavigationStarted(&second_context);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return download_manager_delegate_.currentDownloadTask == nullptr;
  }));
  web_state_.SetCurrentURL(GURL("https://foo.test/files/other_id"));
  web_state_.OnNavigationFinished(&second_context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_TRUE(
      download_manager_delegate_.currentDownloadTask->GetContentDisposition()
          .empty());
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("other_id.pdf")),
            download_manager_delegate_.currentDownloadTask->GenerateFileName());
}

// Tests that uncommitted and same-document navigations do not overwrite or
// clear Content-Disposition and Content-Length from the committed document.
TEST_F(DocumentDownloadTabHelperTest,
       ContentDispositionIgnoredOnUncommittedAndSameDocumentNavigations) {
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test/files/abc123xyz"));
  web_state_.SetContentIsHTML(false);

  web::FakeNavigationContext committed_context;
  committed_context.SetHasCommitted(true);
  committed_context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\r\n"
      "Content-Length: 12345678\r\n"
      "Content-Disposition: inline; filename=\"document.pdf\"\r\n\r\n"));
  web_state_.OnNavigationFinished(&committed_context);

  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetHasCommitted(false);
  uncommitted_context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 204 No Content\r\n"
      "Content-Length: 999\r\n"
      "Content-Disposition: inline; filename=\"ignored.pdf\"\r\n\r\n"));
  web_state_.OnNavigationFinished(&uncommitted_context);

  web::FakeNavigationContext same_document_context;
  same_document_context.SetHasCommitted(true);
  same_document_context.SetIsSameDocument(true);
  web_state_.OnNavigationFinished(&same_document_context);

  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(12345678,
            download_manager_delegate_.currentDownloadTask->GetTotalBytes());
  EXPECT_EQ(
      "inline; filename=\"document.pdf\"",
      download_manager_delegate_.currentDownloadTask->GetContentDisposition());
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("document.pdf")),
            download_manager_delegate_.currentDownloadTask->GenerateFileName());
}

// Tests that Content-Disposition is preserved when the document download task
// is queued behind an active download.
TEST_F(DocumentDownloadTabHelperTest, ContentDispositionPreservedWhenQueued) {
  DownloadManagerTabHelper* download_manager =
      DownloadManagerTabHelper::FromWebState(&web_state_);
  auto task = std::make_unique<web::FakeDownloadTask>(GURL("https://foo.bar"),
                                                      "text/html");
  task->SetState(web::DownloadTask::State::kInProgress);
  web::FakeDownloadTask* task_ptr = task.get();
  download_manager->SetCurrentDownload(std::move(task));

  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test/files/abc123xyz"));
  web_state_.SetContentIsHTML(false);
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\r\n"
      "Content-Disposition: inline; filename=\"queued.pdf\"\r\n\r\n"));
  web_state_.OnNavigationFinished(&context);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_EQ(task_ptr, download_manager_delegate_.currentDownloadTask);
  download_manager_delegate_.currentDownloadTask->Cancel();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return DocumentDownloadTabHelper::FromWebState(&web_state_)
               ->IsDownloadTaskCreatedByCurrentTabHelper() &&
           download_manager_delegate_.currentDownloadTask != nullptr;
  }));

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(
      "inline; filename=\"queued.pdf\"",
      download_manager_delegate_.currentDownloadTask->GetContentDisposition());
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("queued.pdf")),
            download_manager_delegate_.currentDownloadTask->GenerateFileName());
}

// Tests that delegate is asked to follow fullscreen when download is not
// started.
TEST_F(DocumentDownloadTabHelperTest, FollowFullscreen) {
  base::HistogramTester histogram_tester;
  // Create a first task so the task created for download the document starts
  // pending.
  DownloadManagerTabHelper* download_manager =
      DownloadManagerTabHelper::FromWebState(&web_state_);
  auto task = std::make_unique<web::FakeDownloadTask>(GURL("https://foo.bar"),
                                                      "text/html");
  web::FakeDownloadTask* task_ptr = task.get();
  download_manager->SetCurrentDownload(std::move(task));

  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_EQ(task_ptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(GURL("https://foo.bar"),
            download_manager_delegate_.currentDownloadTask->GetOriginalUrl());
  EXPECT_EQ(nullptr, download_manager_delegate_.decidingPolicyForDownload);

  EXPECT_EQ(NO, download_manager_delegate_.shouldObserveFullscreen);

  download_manager_delegate_.currentDownloadTask->Cancel();
  task_environment_.RunUntilIdle();

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(GURL("https://foo.test"),
            download_manager_delegate_.currentDownloadTask->GetOriginalUrl());
  EXPECT_EQ(YES, download_manager_delegate_.shouldObserveFullscreen);

  download_manager_delegate_.currentDownloadTask->Start(
      base::FilePath("/tmp/test"));
  task_environment_.RunUntilIdle();
  EXPECT_EQ(NO, download_manager_delegate_.shouldObserveFullscreen);
}

// Tests that user cancelling previous task is logged correctly.
TEST_F(DocumentDownloadTabHelperTest, ConflictLoggingCancel) {
  base::HistogramTester histogram_tester;
  // Create a first task so the task created for download the document starts
  // pending.
  DownloadManagerTabHelper* download_manager =
      DownloadManagerTabHelper::FromWebState(&web_state_);
  auto task = std::make_unique<web::FakeDownloadTask>(GURL("https://foo.bar"),
                                                      "text/html");
  download_manager->SetCurrentDownload(std::move(task));

  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  download_manager_delegate_.currentDownloadTask->Cancel();
  task_environment_.RunUntilIdle();

  web::FakeNavigationContext new_navigation_context;
  web_state_.OnNavigationStarted(&new_navigation_context);

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kPreviousDownloadWasCancelled, 1);
}

// Tests that previous task completing is logged correctly.
TEST_F(DocumentDownloadTabHelperTest, ConflictLoggingComplete) {
  base::HistogramTester histogram_tester;
  // Create a first task so the task created for download the document starts
  // pending.
  DownloadManagerTabHelper* download_manager =
      DownloadManagerTabHelper::FromWebState(&web_state_);
  auto task = std::make_unique<web::FakeDownloadTask>(GURL("https://foo.bar"),
                                                      "text/html");
  task->SetWebState(&web_state_);
  web::FakeDownloadTask* task_ptr = task.get();
  download_manager->SetCurrentDownload(std::move(task));

  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  task_ptr->SetState(web::DownloadTask::State::kComplete);
  task_environment_.RunUntilIdle();
  download_manager_delegate_.currentDownloadTask->Cancel();
  task_environment_.RunUntilIdle();

  web::FakeNavigationContext new_navigation_context;
  web_state_.OnNavigationStarted(&new_navigation_context);

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kPreviousDownloadCompleted, 1);
}

// Tests that unresolved conflict is logged correctly.
TEST_F(DocumentDownloadTabHelperTest, ConflictLoggingNotFinishing) {
  base::HistogramTester histogram_tester;
  // Create a first task so the task created for download the document starts
  // pending.
  DownloadManagerTabHelper* download_manager =
      DownloadManagerTabHelper::FromWebState(&web_state_);
  auto task = std::make_unique<web::FakeDownloadTask>(GURL("https://foo.bar"),
                                                      "text/html");
  download_manager->SetCurrentDownload(std::move(task));

  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  web::FakeNavigationContext new_navigation_context;
  web_state_.OnNavigationStarted(&new_navigation_context);

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kPreviousDownloadDidNotFinish, 1);
}

// Tests the state of download tasks created from `DocumentDownloadTabHelper`
// are recorded accordingly.
TEST_F(DocumentDownloadTabHelperTest, StateLogging) {
  base::HistogramTester histogram_tester;
  web_state_.SetContentsMimeType("application/pdf");
  web_state_.SetCurrentURL(GURL("https://foo.test"));
  web_state_.SetContentIsHTML(false);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_NE(nullptr, download_manager_delegate_.state);

  download_manager_delegate_.currentDownloadTask->Start(
      base::FilePath("/tmp/test"));
  task_environment_.RunUntilIdle();

  web::FakeNavigationContext context;
  web_state_.OnNavigationStarted(&context);
  task_environment_.RunUntilIdle();

  download_manager_delegate_.currentDownloadTask->Cancel();
  task_environment_.RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadMimeType,
      DownloadMimeTypeResult::AdobePortableDocumentFormat, 1);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadSizeInMB, 0, 1);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kNoConflict, 1);
  histogram_tester.ExpectBucketCount(kIOSDocumentDownloadStateAtNavigation,
                                     DocumentDownloadState::kInProgress, 1);
  histogram_tester.ExpectBucketCount(kIOSDocumentDownloadStateAtNavigation,
                                     DocumentDownloadState::kCancelled, 1);
  histogram_tester.ExpectTotalCount(kIOSDocumentDownloadStateAtNavigation, 2);
  histogram_tester.ExpectUniqueSample(kIOSDocumentDownloadFinalState,
                                      DocumentDownloadState::kCancelled, 1);
}

// Tests that a queued OnPreviousTaskDeleted callback does not re-observe or
// overwrite state when a new document loads before the callback executes.
TEST_F(DocumentDownloadTabHelperTest,
       StalePreviousTaskDeletionDoesNotReobserveOnNewDocumentLoad) {
  QueuePreviousTaskDeletion();

  web_state_.SetCurrentURL(GURL("https://foo.test/second.pdf"));
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);

  web::test::WaitForBackgroundTasks();

  ASSERT_NE(nullptr, download_manager_delegate_.currentDownloadTask);
  EXPECT_EQ(GURL("https://foo.test/second.pdf"),
            download_manager_delegate_.currentDownloadTask->GetOriginalUrl());
  EXPECT_TRUE(DocumentDownloadTabHelper::FromWebState(&web_state_)
                  ->IsDownloadTaskCreatedByCurrentTabHelper());
}

// Tests that a queued OnPreviousTaskDeleted callback does not trigger a
// download or double-log conflict resolution after a new navigation starts.
TEST_F(DocumentDownloadTabHelperTest,
       StalePreviousTaskDeletionIgnoredAfterNavigationStarted) {
  base::HistogramTester histogram_tester;
  QueuePreviousTaskDeletion();

  web::FakeNavigationContext new_navigation_context;
  web_state_.OnNavigationStarted(&new_navigation_context);

  web::test::WaitForBackgroundTasks();

  EXPECT_EQ(nullptr, download_manager_delegate_.currentDownloadTask);
  histogram_tester.ExpectUniqueSample(
      kIOSDocumentDownloadConflictResolution,
      DocumentDownloadConflictResolution::kPreviousDownloadWasCancelled, 1);
}
