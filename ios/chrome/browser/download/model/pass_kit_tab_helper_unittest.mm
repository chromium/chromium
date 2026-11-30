// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/pass_kit_tab_helper.h"

#import <PassKit/PassKit.h>

#import <memory>

#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/task/current_thread.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"
#import "ios/chrome/browser/download/model/download_test_util.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/test/fakes/fake_web_content_handler.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/io_buffer.h"
#import "net/base/net_errors.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

char kUrl[] = "https://test.test/";

}  // namespace

// Test fixture for testing PassKitTabHelper class.
class PassKitTabHelperTest : public PlatformTest {
 protected:
  PassKitTabHelperTest() : handler_([[FakeWebContentHandler alloc] init]) {
    PassKitTabHelper::CreateForWebState(&web_state_);
    web_state_.WasShown();
    PassKitTabHelper::FromWebState(&web_state_)
        ->SetWebContentsHandler(handler_);
  }

  PassKitTabHelper* tab_helper() {
    return PassKitTabHelper::FromWebState(&web_state_);
  }

  // Starts an in-flight PassKit download and returns the non-owning task
  // pointer.
  web::FakeDownloadTask* StartInFlightPassKitDownload() {
    auto task =
        std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
    web::FakeDownloadTask* task_ptr = task.get();
    tab_helper()->Download(std::move(task));
    return task_ptr;
  }

  // Starts and completes a bundled `.pkpasses` download so `UnzipData()` is
  // queued on the background thread pool.
  void StartInFlightBundledPassUnzip() {
    auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl),
                                                        kPkBundledPassMimeType);
    web::FakeDownloadTask* task_ptr = task.get();
    tab_helper()->Download(std::move(task));

    std::string pass_data =
        testing::GetTestFileContents(testing::kBundledPkPassFilePath);
    NSData* data = [NSData dataWithBytes:pass_data.data()
                                  length:pass_data.size()];
    task_ptr->SetResponseData(data);
    task_ptr->SetDone(true);
  }

  // Flushes background `ThreadPool` tasks and drains pending main-sequence
  // replies using an explicit `QuitClosure()`.
  void FlushPendingTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  web::WebTaskEnvironment task_environment_;
  web::FakeWebState web_state_;
  FakeWebContentHandler* handler_;
  base::HistogramTester histogram_tester_;
};

// Tests downloading empty pkpass file.
TEST_F(PassKitTabHelperTest, EmptyBundledFile) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl),
                                                      kPkBundledPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));
  task_ptr->SetDone(true);

  base::test::RunUntil([&]() { return handler_.called; });

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool() {
        return handler_.called;
      }));

  EXPECT_EQ(1U, handler_.passes.count);
  EXPECT_TRUE([handler_.passes.firstObject isKindOfClass:[NSNull class]]);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadBundledPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kParsingFailure),
      1);
}

// Tests downloading a valid bundle pkpass file.
TEST_F(PassKitTabHelperTest, ValidBundledPassKitFile) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl),
                                                      kPkBundledPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  std::string pass_data =
      testing::GetTestFileContents(testing::kBundledPkPassFilePath);
  NSData* data = [NSData dataWithBytes:pass_data.data()
                                length:pass_data.size()];
  task_ptr->SetResponseData(data);
  task_ptr->SetDone(true);

  base::test::RunUntil([&]() { return handler_.called; });

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool() {
        return handler_.called;
      }));

  ASSERT_EQ(2U, handler_.passes.count);
  PKPass* first_pass = handler_.passes[0];
  ASSERT_TRUE([first_pass isKindOfClass:[PKPass class]]);
  EXPECT_EQ(PKPassTypeBarcode, first_pass.passType);
  EXPECT_NSEQ(@"pass.com.apple.devpubs.example", first_pass.passTypeIdentifier);
  EXPECT_NSEQ(@"Toy Town", first_pass.organizationName);

  PKPass* second_pass = handler_.passes[1];
  ASSERT_TRUE([second_pass isKindOfClass:[PKPass class]]);
  EXPECT_EQ(PKPassTypeBarcode, second_pass.passType);
  EXPECT_NSEQ(@"pass.google.chrome.test", second_pass.passTypeIdentifier);
  EXPECT_NSEQ(@"Paw Planet", second_pass.organizationName);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadBundledPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kSuccessful),
      1);
}

// Tests downloading a bundle pkpass file containing one valid pass and an
// invalid one.
TEST_F(PassKitTabHelperTest, SemiValidBundledPassKitFile) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl),
                                                      kPkBundledPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  std::string pass_data =
      testing::GetTestFileContents(testing::kSemiValidBundledPkPassFilePath);
  NSData* data = [NSData dataWithBytes:pass_data.data()
                                length:pass_data.size()];
  task_ptr->SetResponseData(data);
  task_ptr->SetDone(true);

  base::test::RunUntil([&]() { return handler_.called; });

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool() {
        return handler_.called;
      }));

  ASSERT_EQ(1U, handler_.passes.count);
  PKPass* first_pass = handler_.passes[0];
  ASSERT_TRUE([first_pass isKindOfClass:[PKPass class]]);
  EXPECT_EQ(PKPassTypeBarcode, first_pass.passType);
  EXPECT_NSEQ(@"pass.com.apple.devpubs.example", first_pass.passTypeIdentifier);
  EXPECT_NSEQ(@"Toy Town", first_pass.organizationName);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadBundledPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kPartialFailure),
      1);
}

// Tests downloading an invalid bundle pass.
TEST_F(PassKitTabHelperTest, InvalidBundledPassKitFile) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl),
                                                      kPkBundledPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  // Use the pass file as bundle pass for invalid data.
  std::string pass_data =
      testing::GetTestFileContents(testing::kPkPassFilePath);
  NSData* data = [NSData dataWithBytes:pass_data.data()
                                length:pass_data.size()];
  task_ptr->SetResponseData(data);
  task_ptr->SetDone(true);

  base::test::RunUntil([&]() { return handler_.called; });

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool() {
        return handler_.called;
      }));

  ASSERT_EQ(1U, handler_.passes.count);
  EXPECT_TRUE([handler_.passes.firstObject isKindOfClass:[NSNull class]]);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadBundledPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kParsingFailure),
      1);
}

// Tests downloading empty pkpass file.
TEST_F(PassKitTabHelperTest, EmptyFile) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));
  task_ptr->SetDone(true);
  EXPECT_EQ(1U, handler_.passes.count);
  EXPECT_TRUE([handler_.passes.firstObject isKindOfClass:[NSNull class]]);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kParsingFailure),
      1);
}

// Tests downloading 2 empty pkpass files.
TEST_F(PassKitTabHelperTest, MultipleEmptyFiles) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  auto task2 =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr2 = task2.get();
  tab_helper()->Download(std::move(task2));

  task_ptr->SetDone(true);
  EXPECT_EQ(1U, handler_.passes.count);
  EXPECT_TRUE([handler_.passes.firstObject isKindOfClass:[NSNull class]]);

  task_ptr2->SetDone(true);
  EXPECT_EQ(2U, handler_.passes.count);
  EXPECT_TRUE([handler_.passes.lastObject isKindOfClass:[NSNull class]]);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kParsingFailure),
      2);
}

// Tests downloading a valid pkpass file.
TEST_F(PassKitTabHelperTest, ValidPassKitFile) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  std::string pass_data =
      testing::GetTestFileContents(testing::kPkPassFilePath);
  NSData* data = [NSData dataWithBytes:pass_data.data()
                                length:pass_data.size()];
  task_ptr->SetResponseData(data);
  task_ptr->SetDone(true);

  EXPECT_EQ(1U, handler_.passes.count);
  PKPass* pass = handler_.passes.firstObject;
  EXPECT_TRUE([pass isKindOfClass:[PKPass class]]);
  EXPECT_EQ(PKPassTypeBarcode, pass.passType);
  EXPECT_NSEQ(@"pass.com.apple.devpubs.example", pass.passTypeIdentifier);
  EXPECT_NSEQ(@"Toy Town", pass.organizationName);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kSuccessful),
      1);
}

// Tests the change of MIME type during the download. Can happen if the second
// response returned authentication page.
TEST_F(PassKitTabHelperTest, MimeTypeChange) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));
  task_ptr->SetMimeType("text/html");
  task_ptr->SetDone(true);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kWrongMimeTypeFailure),
      1);
}

// Tests that DownloadPassKitResult::kOtherFailure metric is reported if
// download fails with an error.
TEST_F(PassKitTabHelperTest, DownloadError) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));
  task_ptr->SetErrorCode(net::ERR_INTERNET_DISCONNECTED);
  task_ptr->SetDone(true);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kOtherFailure),
      1);
}

// Tests that DownloadPassKitResult::kUnauthorizedFailure metric is reported if
// download HTTP response code is 401.
TEST_F(PassKitTabHelperTest, UnauthorizedHttpResponse) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));
  task_ptr->SetHttpCode(401);
  task_ptr->SetDone(true);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kUnauthorizedFailure),
      1);
}

// Tests that DownloadPassKitResult::kUnauthorizedFailure metric is reported if
// download HTTP response code is 403.
TEST_F(PassKitTabHelperTest, ForbiddenHttpResponse) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));
  task_ptr->SetHttpCode(403);
  task_ptr->SetDone(true);

  histogram_tester_.ExpectUniqueSample(
      kUmaDownloadPassKitResult,
      static_cast<base::HistogramBase::Sample32>(
          DownloadPassKitResult::kUnauthorizedFailure),
      1);
}

// Tests that PassKit downloads triggered while the tab is hidden are dropped
// and not replayed when the tab is later shown.
TEST_F(PassKitTabHelperTest, DropsPassKitDownloadWhenHidden) {
  web_state_.WasHidden();

  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kPkPassMimeType);
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  tab_helper()->Download(std::move(task));

  EXPECT_FALSE(weak_task);
  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);

  web_state_.WasShown();
  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);
  histogram_tester_.ExpectTotalCount(kUmaDownloadPassKitResult, 0);
}

// Tests that an in-flight PassKit download is cancelled and not replayed if
// the tab becomes hidden before completion.
TEST_F(PassKitTabHelperTest, CancelsInFlightDownloadWhenHidden) {
  web::FakeDownloadTask* task_ptr = StartInFlightPassKitDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  web_state_.WasHidden();
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);
  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);

  web_state_.WasShown();
  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);
  histogram_tester_.ExpectTotalCount(kUmaDownloadPassKitResult, 0);
}

// Tests that an asynchronous bundled PassKit unzip callback is dropped when the
// tab becomes hidden before unzipping completes, even if the tab becomes
// visible again before the background unzip finishes.
TEST_F(PassKitTabHelperTest, InFlightBundledUnzipCancelledWhenHidden) {
  StartInFlightBundledPassUnzip();

  // Hide and re-show the tab before `UnzipData()` finishes so the test verifies
  // that `WasHidden()` itself invalidated the pending callback (rather than
  // relying on the visibility guard in `OnDownloadDataAllRead()`).
  web_state_.WasHidden();
  web_state_.WasShown();
  FlushPendingTasks();

  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);
  histogram_tester_.ExpectTotalCount(kUmaDownloadBundledPassKitResult, 0);
}

// Tests that an in-flight PassKit download is cancelled on cross-document
// navigation start, while same-document navigation preserves it.
TEST_F(PassKitTabHelperTest, InFlightDownloadCancelledOnNavigationStart) {
  web::FakeDownloadTask* task_ptr = StartInFlightPassKitDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  DispatchSameDocumentNavigationStarted(&web_state_);
  EXPECT_FALSE(cancellation_observer.cancelled());
  EXPECT_TRUE(weak_task);

  DispatchCrossDocumentNavigationStarted(&web_state_);
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);
  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);
}

// Tests that an in-flight PassKit download is cancelled when a committed
// cross-document navigation finishes, while uncommitted and same-document
// finishes preserve it.
TEST_F(PassKitTabHelperTest, InFlightDownloadCancelledOnNavigationFinish) {
  web::FakeDownloadTask* task_ptr = StartInFlightPassKitDownload();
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
  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);
}

// Tests that an asynchronous bundled PassKit unzip callback is dropped when a
// cross-document navigation starts before unzipping completes.
TEST_F(PassKitTabHelperTest, InFlightBundledUnzipCancelledOnNavigationStart) {
  StartInFlightBundledPassUnzip();

  // Immediately start a cross-document navigation before `UnzipData()`
  // completes.
  DispatchCrossDocumentNavigationStarted(&web_state_);
  FlushPendingTasks();

  EXPECT_FALSE(handler_.called);
  EXPECT_EQ(0U, handler_.passes.count);
  histogram_tester_.ExpectTotalCount(kUmaDownloadBundledPassKitResult, 0);
}
