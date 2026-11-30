// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/ar_quick_look_tab_helper.h"

#import <memory>
#import <string>

#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "ios/chrome/browser/download/model/download_directory_util.h"
#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/test/fakes/fake_ar_quick_look_tab_helper_delegate.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/test/download_task_test_util.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/net_errors.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

const char kHistogramName[] = "Download.IOSDownloadARModelState.USDZ";
const char kUrl[] = "https://test.test/";
const char kUrlDisallowingScaling[] =
    "https://test.test/#allowsContentScaling=0";
const char kUrlWithCanonicalWebPageUrl[] =
    "https://test.test/#canonicalWebPageURL=https%3A%2F%2Fwww.google.com";
const char kCanonicalWebPageUrlValue[] = "https://www.google.com";

const base::FilePath::CharType kTestSuggestedFileName[] =
    FILE_PATH_LITERAL("important_file.zip");
const base::FilePath::CharType kTestUsdzFileName[] =
    FILE_PATH_LITERAL("important_file.usdz");

}  // namespace

// Test fixture for testing ARQuickLookTabHelper class.
class ARQuickLookTabHelperTest : public PlatformTest,
                                 public ::testing::WithParamInterface<char*> {
 protected:
  ARQuickLookTabHelperTest()
      : delegate_([[FakeARQuickLookTabHelperDelegate alloc] init]) {
    ARQuickLookTabHelper::CreateForWebState(&web_state_);
    web_state_.WasShown();
    ARQuickLookTabHelper::FromWebState(&web_state_)->set_delegate(delegate_);
  }

  ARQuickLookTabHelper* tab_helper() {
    return ARQuickLookTabHelper::FromWebState(&web_state_);
  }

  FakeARQuickLookTabHelperDelegate* delegate() { return delegate_; }

  base::HistogramTester* histogram_tester() { return &histogram_tester_; }

  // Creates a USDZ `FakeDownloadTask`, starts it via `tab_helper()`, and waits
  // for the task to transition to in-progress.
  web::FakeDownloadTask* StartInFlightUsdzDownload() {
    auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), "other");
    task->SetGeneratedFileName(base::FilePath(kTestUsdzFileName));
    web::FakeDownloadTask* task_ptr = task.get();
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
    return task_ptr;
  }

  web::FakeWebState web_state_;

 private:
  web::WebTaskEnvironment task_environment_;
  FakeARQuickLookTabHelperDelegate* delegate_;
  base::HistogramTester histogram_tester_;
};

// Tests successfully downloading a USDZ file with the appropriate extension.
TEST_F(ARQuickLookTabHelperTest, SuccessFileExtension) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), "other");
  task->SetGeneratedFileName(base::FilePath(kTestUsdzFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);
  EXPECT_TRUE(delegate().allowsContentScaling);
  EXPECT_FALSE(delegate().canonicalWebPageURL);

  // Downloaded file should be located in download directory.
  base::FilePath file = task_ptr->GetResponsePath();
  base::FilePath download_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&download_dir));
  EXPECT_TRUE(download_dir.IsParent(file));

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests successfully downloading a USDZ file with the appropriate content-type.
TEST_P(ARQuickLookTabHelperTest, SuccessContentType) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);
  EXPECT_TRUE(delegate().allowsContentScaling);
  EXPECT_FALSE(delegate().canonicalWebPageURL);

  // Downloaded file should be located in download directory.
  base::FilePath file = task_ptr->GetResponsePath();
  base::FilePath download_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&download_dir));
  EXPECT_TRUE(download_dir.IsParent(file));

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests successfully downloading a USDZ file when the specified URL includes
// a fragment that disallows content scaling.
TEST_P(ARQuickLookTabHelperTest, DisallowsContentScaling) {
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL(kUrlDisallowingScaling), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);
  EXPECT_FALSE(delegate().allowsContentScaling);
  EXPECT_FALSE(delegate().canonicalWebPageURL);

  // Downloaded file should be located in download directory.
  base::FilePath file = task_ptr->GetResponsePath();
  base::FilePath download_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&download_dir));
  EXPECT_TRUE(download_dir.IsParent(file));

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests allowsContentScaling to be disabled given a specified URL includes a
// fragment that disallows content scaling and has a query string with more than
// one key-value pair.
TEST_P(ARQuickLookTabHelperTest, DisallowsContentScalingExtendedQuery) {
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://test.test/#allowsContentScaling=0&testing=5"), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_FALSE(delegate().allowsContentScaling);
}

// Tests successfully downloading a USDZ file when the specified URL includes
// a fragment that is unrelated to content scaling.
TEST_P(ARQuickLookTabHelperTest, AllowsContentScaling) {
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://test.test/#randomFragment=0"), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);
  EXPECT_TRUE(delegate().allowsContentScaling);
  EXPECT_FALSE(delegate().canonicalWebPageURL);

  // Downloaded file should be located in download directory.
  base::FilePath file = task_ptr->GetResponsePath();
  base::FilePath download_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&download_dir));
  EXPECT_TRUE(download_dir.IsParent(file));

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests allowsContentScaling to be allowed given specified URLs where query
// value isn't 0
TEST_P(ARQuickLookTabHelperTest, AllowContentScalingEqualToOne) {
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://test.test/#allowsContentScaling=1"), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_TRUE(delegate().allowsContentScaling);
}

// Tests allowsContentScaling to be allowed given specified URLs where query
// value is a random string
TEST_P(ARQuickLookTabHelperTest, AllowContentScalingEqualToRandomValue) {
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://test.test/#allowsContentScaling=randomThing"), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_TRUE(delegate().allowsContentScaling);
}

// Tests successfully downloading a USDZ file when the specified URL includes
// a canonical url to use when presenting the share sheet.
TEST_P(ARQuickLookTabHelperTest, CanonicalWebPageURL) {
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL(kUrlWithCanonicalWebPageUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);
  EXPECT_TRUE(delegate().allowsContentScaling);
  EXPECT_NSEQ(delegate().canonicalWebPageURL,
              net::NSURLWithGURL(GURL(kCanonicalWebPageUrlValue)));

  // Downloaded file should be located in download directory.
  base::FilePath file = task_ptr->GetResponsePath();
  base::FilePath download_dir;
  ASSERT_TRUE(GetTempDownloadsDirectory(&download_dir));
  EXPECT_TRUE(download_dir.IsParent(file));

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests replacing the download task before it make any progress.
TEST_P(ARQuickLookTabHelperTest, ReplaceStartedNoProgressDownload) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  tab_helper()->Download(std::move(task));

  auto task2 = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task2->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr2 = task2.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr2);
    tab_helper()->Download(std::move(task2));
    observer.Wait();
  }

  task_ptr2->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      2);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      2);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests replacing the download task while it's in progress.
TEST_P(ARQuickLookTabHelperTest, ReplaceInProgressDownload) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  auto task2 = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task2->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr2 = task2.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr2);
    tab_helper()->Download(std::move(task2));
    observer.Wait();
  }

  task_ptr2->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);
  EXPECT_TRUE([delegate().fileURLs.firstObject isKindOfClass:[NSURL class]]);

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      2);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      2);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      1);
}

// Tests the change of MIME type during the download. Can happen if the second
// response returned authentication page.
TEST_P(ARQuickLookTabHelperTest, MimeTypeChange) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetMimeType("text/html");
  task_ptr->SetDone(true);
  EXPECT_EQ(0U, delegate().fileURLs.count);

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kWrongMimeTypeFailure),
      1);
}

// Tests the download failing with an error.
TEST_P(ARQuickLookTabHelperTest, DownloadError) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetErrorCode(net::ERR_INTERNET_DISCONNECTED);
  task_ptr->SetDone(true);
  EXPECT_EQ(0U, delegate().fileURLs.count);

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kOtherFailure),
      1);
}

// Tests download HTTP response code of 401.
TEST_P(ARQuickLookTabHelperTest, UnauthorizedHttpResponse) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetHttpCode(401);
  task_ptr->SetDone(true);
  EXPECT_EQ(0U, delegate().fileURLs.count);

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kUnauthorizedFailure),
      1);
}

// Tests download HTTP response code of 403.
TEST_P(ARQuickLookTabHelperTest, ForbiddenHttpResponse) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), GetParam());
  task->SetGeneratedFileName(base::FilePath(kTestSuggestedFileName));
  web::FakeDownloadTask* task_ptr = task.get();

  {
    web::test::WaitDownloadTaskUpdated observer(task_ptr);
    tab_helper()->Download(std::move(task));
    observer.Wait();
  }

  task_ptr->SetHttpCode(403);
  task_ptr->SetDone(true);
  EXPECT_EQ(0U, delegate().fileURLs.count);

  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kUnauthorizedFailure),
      1);
}

// Tests that AR Quick Look downloads triggered while the tab is hidden are
// dropped and not replayed when the tab is later shown.
TEST_F(ARQuickLookTabHelperTest, DropsARPreviewWhenHidden) {
  web_state_.WasHidden();

  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), "other");
  task->SetGeneratedFileName(base::FilePath(kTestUsdzFileName));
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  tab_helper()->Download(std::move(task));

  EXPECT_FALSE(weak_task);
  EXPECT_EQ(0U, delegate().fileURLs.count);

  web_state_.WasShown();
  EXPECT_EQ(0U, delegate().fileURLs.count);
  histogram_tester()->ExpectTotalCount(kHistogramName, 0);
}

// Tests that an in-flight AR Quick Look download is cancelled and not replayed
// if the tab becomes hidden before completion.
TEST_F(ARQuickLookTabHelperTest, CancelsInFlightDownloadWhenHidden) {
  web::FakeDownloadTask* task_ptr = StartInFlightUsdzDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  web_state_.WasHidden();
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);
  EXPECT_EQ(0U, delegate().fileURLs.count);

  web_state_.WasShown();
  EXPECT_EQ(0U, delegate().fileURLs.count);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kCreated),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kStarted),
      1);
  histogram_tester()->ExpectBucketCount(
      kHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          IOSDownloadARModelState::kSuccessful),
      0);
  histogram_tester()->ExpectTotalCount(kHistogramName, 2);
}

// Tests that `WasHidden()` after a completed AR Quick Look download (e.g., when
// `ARQuickLookCoordinator` presents `QLPreviewController` and notifies
// `DidCoverWebContent()`) does not cancel the completed task, preserving the
// downloaded file for preview.
TEST_F(ARQuickLookTabHelperTest, WasHiddenAfterCompletionDoesNotCancelTask) {
  web::FakeDownloadTask* task_ptr = StartInFlightUsdzDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, delegate().fileURLs.count);

  web_state_.WasHidden();
  EXPECT_FALSE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);
}

// Tests that an in-flight AR Quick Look download is cancelled on cross-document
// navigation start, while same-document navigation preserves it.
TEST_F(ARQuickLookTabHelperTest, InFlightDownloadCancelledOnNavigationStart) {
  web::FakeDownloadTask* task_ptr = StartInFlightUsdzDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  DispatchSameDocumentNavigationStarted(&web_state_);
  EXPECT_FALSE(cancellation_observer.cancelled());
  EXPECT_TRUE(weak_task);

  DispatchCrossDocumentNavigationStarted(&web_state_);
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);
  EXPECT_EQ(0U, delegate().fileURLs.count);
}

// Tests that an in-flight AR Quick Look download is cancelled when a committed
// cross-document navigation finishes, while uncommitted and same-document
// finishes preserve it.
TEST_F(ARQuickLookTabHelperTest, InFlightDownloadCancelledOnNavigationFinish) {
  web::FakeDownloadTask* task_ptr = StartInFlightUsdzDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  DispatchUncommittedCrossDocumentNavigationFinished(&web_state_);
  EXPECT_FALSE(cancellation_observer.cancelled());
  EXPECT_TRUE(weak_task);

  DispatchCommittedSameDocumentNavigationFinished(&web_state_);
  EXPECT_FALSE(cancellation_observer.cancelled());
  EXPECT_TRUE(weak_task);

  DispatchCommittedCrossDocumentNavigationFinished(&web_state_);
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);
  EXPECT_EQ(0U, delegate().fileURLs.count);
}

INSTANTIATE_TEST_SUITE_P(,
                         ARQuickLookTabHelperTest,
                         ::testing::Values(kUsdzMimeType,
                                           kLegacyUsdzMimeType,
                                           kLegacyPixarUsdzMimeType));
