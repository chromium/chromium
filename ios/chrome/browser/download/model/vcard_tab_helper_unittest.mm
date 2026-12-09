// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/vcard_tab_helper.h"

#import <Contacts/Contacts.h>

#import <string>

#import "base/files/file_path.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/notreached.h"
#import "base/observer_list.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"
#import "ios/chrome/browser/download/model/download_test_util.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/download/download_task_observer.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "net/base/net_errors.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

char kUrl[] = "https://test.test/";

NSData* LoadSampleVcardData() {
  std::string vcard = testing::GetTestFileContents(testing::kVcardFilePath);
  return [NSData dataWithBytes:vcard.data() length:vcard.size()];
}

// Minimal DownloadTask whose GetResponseData() stores the callback in an
// externally owned slot instead of invoking it synchronously.
class DeferredResponseDataTask final : public web::DownloadTask {
 public:
  explicit DeferredResponseDataTask(
      ResponseDataReadCallback* pending_read_callback)
      : pending_read_callback_(pending_read_callback) {}

  ~DeferredResponseDataTask() final = default;

  void TriggerComplete() {
    state_ = State::kComplete;
    observers_.Notify(&web::DownloadTaskObserver::OnDownloadUpdated, this);
  }

  // web::DownloadTask:
  web::WebState* GetWebState() final { NOTREACHED(); }
  State GetState() const final { return state_; }
  void Start(const base::FilePath& path) final { state_ = State::kInProgress; }
  void Cancel() final { state_ = State::kCancelled; }
  void GetResponseData(ResponseDataReadCallback callback) const final {
    *pending_read_callback_ = std::move(callback);
  }
  const base::FilePath& GetResponsePath() const final { NOTREACHED(); }
  NSString* GetIdentifier() const final { NOTREACHED(); }
  const GURL& GetOriginalUrl() const final { NOTREACHED(); }
  const GURL& GetRedirectedUrl() const final { NOTREACHED(); }
  NSString* GetOriginatingHost() const final { NOTREACHED(); }
  NSString* GetHttpMethod() const final { NOTREACHED(); }
  bool IsDone() const final { return state_ == State::kComplete; }
  int GetErrorCode() const final { return 0; }
  int GetHttpCode() const final { return -1; }
  int64_t GetTotalBytes() const final { return -1; }
  int64_t GetReceivedBytes() const final { return 0; }
  int GetPercentComplete() const final { return -1; }
  std::string GetContentDisposition() const final { NOTREACHED(); }
  std::string GetOriginalMimeType() const final { return kVcardMimeType; }
  std::string GetMimeType() const final { return kVcardMimeType; }
  base::FilePath GenerateFileName() const final { NOTREACHED(); }
  base::WeakPtr<DownloadTask> GetWeakPtr() final {
    return weak_factory_.GetWeakPtr();
  }
  bool HasPerformedBackgroundDownload() const final { return false; }
  void AddObserver(web::DownloadTaskObserver* observer) final {
    observers_.AddObserver(observer);
  }
  void RemoveObserver(web::DownloadTaskObserver* observer) final {
    observers_.RemoveObserver(observer);
  }

 private:
  State state_ = State::kNotStarted;
  raw_ptr<ResponseDataReadCallback> pending_read_callback_;
  base::ObserverList<web::DownloadTaskObserver, /*check_empty=*/true>
      observers_;
  base::WeakPtrFactory<DeferredResponseDataTask> weak_factory_{this};
};

}  // namespace

// Test fixture for testing VcardTabHelperTest class.
class VcardTabHelperTest : public PlatformTest {
 protected:
  VcardTabHelperTest() {
    VcardTabHelper::CreateForWebState(&web_state_);
    web_state_.WasShown();
  }

  VcardTabHelper* tab_helper() {
    return VcardTabHelper::FromWebState(&web_state_);
  }

  // Installs a strict `VcardTabHelperDelegate` mock on `tab_helper()` so any
  // unexpected delegate call fails the test.
  OCMockObject<VcardTabHelperDelegate>* InstallStrictDelegate() {
    OCMockObject<VcardTabHelperDelegate>* mock_handler =
        OCMStrictProtocolMock(@protocol(VcardTabHelperDelegate));
    tab_helper()->set_delegate(mock_handler);
    return mock_handler;
  }

  // Starts an in-flight vCard download and returns the non-owning task pointer.
  web::FakeDownloadTask* StartInFlightVcardDownload(
      const std::string& mime_type = kVcardMimeType) {
    auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), mime_type);
    web::FakeDownloadTask* task_ptr = task.get();
    tab_helper()->Download(std::move(task));
    return task_ptr;
  }

  // Flushes ThreadPool parsing tasks and pending main-sequence replies.
  void FlushPendingTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::test::TestFuture<void> future;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // Runs a valid vCard download with `mime_type` and verifies the parsed
  // contact and originating WebState are forwarded to the delegate.
  void VerifyValidVcardDownload(const std::string& mime_type) {
    OCMockObject<VcardTabHelperDelegate>* mock_handler =
        InstallStrictDelegate();
    web::FakeDownloadTask* task_ptr = StartInFlightVcardDownload(mime_type);

    OCMExpect([mock_handler
        openVcardContact:[OCMArg checkWithBlock:^BOOL(CNContact* contact) {
          return [contact.givenName isEqualToString:@"Mark"] &&
                 [contact.familyName isEqualToString:@"Chang"];
        }]
             forWebState:&web_state_]);

    task_ptr->SetResponseData(LoadSampleVcardData());
    task_ptr->SetDone(true);
    FlushPendingTasks();

    EXPECT_OCMOCK_VERIFY(mock_handler);
  }

  base::test::TaskEnvironment task_environment_;
  web::FakeWebState web_state_;
};

// Tests downloading a valid vcard file.
TEST_F(VcardTabHelperTest, ValidVcardFile) {
  VerifyValidVcardDownload(kVcardMimeType);
}

// Tests downloading a valid vcard file with the older text/x-vcard MIME type.
TEST_F(VcardTabHelperTest, ValidXVcardFile) {
  VerifyValidVcardDownload(kXVcardMimeType);
}

// Tests that vCard downloads triggered while the tab is hidden are dropped and
// not replayed when the tab is later shown.
TEST_F(VcardTabHelperTest, DropsVcardDownloadWhenHidden) {
  web_state_.WasHidden();
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  tab_helper()->Download(std::move(task));

  EXPECT_FALSE(weak_task);

  web_state_.WasShown();
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that an in-flight vCard download is cancelled and not replayed if the
// tab becomes hidden before completion.
TEST_F(VcardTabHelperTest, CancelsInFlightDownloadWhenHidden) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();
  web::FakeDownloadTask* task_ptr = StartInFlightVcardDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  web_state_.WasHidden();
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);

  web_state_.WasShown();
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that an in-flight vCard download is cancelled on cross-document
// navigation start, while same-document navigation preserves it.
TEST_F(VcardTabHelperTest, InFlightDownloadCancelledOnNavigationStart) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();
  web::FakeDownloadTask* task_ptr = StartInFlightVcardDownload();
  base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(task_ptr);
  ASSERT_TRUE(weak_task);

  DispatchSameDocumentNavigationStarted(&web_state_);
  EXPECT_FALSE(cancellation_observer.cancelled());
  EXPECT_TRUE(weak_task);

  DispatchCrossDocumentNavigationStarted(&web_state_);
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_task);

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that an in-flight vCard download is cancelled when a committed
// cross-document navigation finishes, while uncommitted and same-document
// finishes preserve it.
TEST_F(VcardTabHelperTest, InFlightDownloadCancelledOnNavigationFinish) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();
  web::FakeDownloadTask* task_ptr = StartInFlightVcardDownload();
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

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that vCard downloads exceeding the size limit are rejected and recorded
// pre-start, mid-flight, and at response read, while the exact size limit is
// accepted without recording the rejection histogram.
TEST_F(VcardTabHelperTest, RejectsDownloadsExceedingSizeLimit) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();
  base::HistogramTester histogram_tester;

  // Rejected before starting when Content-Length exceeds the limit, without
  // cancelling an already-active download.
  web::FakeDownloadTask* mid_flight = StartInFlightVcardDownload();
  base::WeakPtr<web::DownloadTask> weak_mid_flight = mid_flight->GetWeakPtr();
  DownloadCancellationObserver cancellation_observer(mid_flight);
  ASSERT_TRUE(weak_mid_flight);
  auto pre_start =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  pre_start->SetTotalBytes(3 * 1024 * 1024);
  base::WeakPtr<web::DownloadTask> weak_pre_start = pre_start->GetWeakPtr();
  tab_helper()->Download(std::move(pre_start));
  EXPECT_FALSE(weak_pre_start);
  EXPECT_FALSE(cancellation_observer.cancelled());
  ASSERT_TRUE(weak_mid_flight);
  histogram_tester.ExpectBucketCount(
      kIOSVcardDownloadExceededSizeLimitHistogram, 3, 1);

  // Aborted mid-flight when received bytes exceed the limit.
  mid_flight->SetResponseData(LoadSampleVcardData());
  mid_flight->SetReceivedBytes(4 * 1024 * 1024);
  EXPECT_TRUE(cancellation_observer.cancelled());
  EXPECT_FALSE(weak_mid_flight);
  histogram_tester.ExpectBucketCount(
      kIOSVcardDownloadExceededSizeLimitHistogram, 4, 1);

  // Dropped at response read if response data exceeds the limit without updated
  // byte counts.
  web::FakeDownloadTask* large_data_task = StartInFlightVcardDownload();
  NSData* large_data =
      [NSMutableData dataWithLength:kMaxVcardDownloadBytes + 1];
  large_data_task->SetResponseData(large_data);
  large_data_task->SetDone(true);
  histogram_tester.ExpectBucketCount(
      kIOSVcardDownloadExceededSizeLimitHistogram, 2, 1);

  // Exact limit is accepted pre-start, in progress updates, and on response
  // read without recording the rejection histogram.
  NSMutableData* exact_limit_data = [LoadSampleVcardData() mutableCopy];
  ASSERT_LE(exact_limit_data.length,
            static_cast<NSUInteger>(kMaxVcardDownloadBytes));
  std::string padding(kMaxVcardDownloadBytes - exact_limit_data.length, '\n');
  [exact_limit_data appendBytes:padding.data() length:padding.size()];
  auto exact_limit_task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  exact_limit_task->SetTotalBytes(kMaxVcardDownloadBytes);
  web::FakeDownloadTask* exact_limit = exact_limit_task.get();
  base::WeakPtr<web::DownloadTask> weak_exact_limit = exact_limit->GetWeakPtr();
  tab_helper()->Download(std::move(exact_limit_task));
  ASSERT_TRUE(weak_exact_limit);
  OCMExpect([mock_handler openVcardContact:OCMOCK_ANY forWebState:&web_state_]);
  exact_limit->SetReceivedBytes(kMaxVcardDownloadBytes);
  ASSERT_TRUE(weak_exact_limit);
  exact_limit->SetResponseData(exact_limit_data);
  exact_limit->SetDone(true);
  FlushPendingTasks();

  histogram_tester.ExpectTotalCount(kIOSVcardDownloadExceededSizeLimitHistogram,
                                    3);
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that `kIOSVcardDownloadSizeLimit` supports overriding `max_bytes` via
// Finch and disabling enforcement when turned off.
TEST_F(VcardTabHelperTest, SizeLimitFeatureParamAndKillSwitch) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();
  base::HistogramTester histogram_tester;

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(kIOSVcardDownloadSizeLimit,
                                                    {{"max_bytes", "1024"}});

    auto over_param =
        std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
    over_param->SetTotalBytes(1025);
    base::WeakPtr<web::DownloadTask> weak_over_param = over_param->GetWeakPtr();
    tab_helper()->Download(std::move(over_param));
    EXPECT_FALSE(weak_over_param);
    histogram_tester.ExpectUniqueSample(
        kIOSVcardDownloadExceededSizeLimitHistogram, 0, 1);

    NSData* sample_data = LoadSampleVcardData();
    ASSERT_LE(sample_data.length, 1024U);
    web::FakeDownloadTask* under_param = StartInFlightVcardDownload();
    OCMExpect([mock_handler openVcardContact:OCMOCK_ANY
                                 forWebState:&web_state_]);
    under_param->SetResponseData(sample_data);
    under_param->SetDone(true);
    FlushPendingTasks();
    EXPECT_OCMOCK_VERIFY(mock_handler);
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kIOSVcardDownloadSizeLimit);

    NSMutableData* large_data = [LoadSampleVcardData() mutableCopy];
    std::string padding(kMaxVcardDownloadBytes + 1 - large_data.length, '\n');
    [large_data appendBytes:padding.data() length:padding.size()];
    auto task =
        std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
    task->SetTotalBytes(kMaxVcardDownloadBytes + 1);
    web::FakeDownloadTask* task_ptr = task.get();
    base::WeakPtr<web::DownloadTask> weak_task = task_ptr->GetWeakPtr();
    tab_helper()->Download(std::move(task));
    ASSERT_TRUE(weak_task);
    OCMExpect([mock_handler openVcardContact:OCMOCK_ANY
                                 forWebState:&web_state_]);
    task_ptr->SetReceivedBytes(kMaxVcardDownloadBytes + 1);
    ASSERT_TRUE(weak_task);
    task_ptr->SetResponseData(large_data);
    task_ptr->SetDone(true);
    FlushPendingTasks();
    EXPECT_OCMOCK_VERIFY(mock_handler);
  }

  histogram_tester.ExpectTotalCount(kIOSVcardDownloadExceededSizeLimitHistogram,
                                    1);
}

// Tests that failed, cancelled, error-bearing, or empty tasks never dispatch to
// the delegate.
TEST_F(VcardTabHelperTest, DropsFailedDownloads) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  for (web::DownloadTask::State state :
       {web::DownloadTask::State::kFailed,
        web::DownloadTask::State::kFailedNotResumable,
        web::DownloadTask::State::kCancelled}) {
    web::FakeDownloadTask* task = StartInFlightVcardDownload();
    base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
    ASSERT_TRUE(weak_task);
    task->SetResponseData(LoadSampleVcardData());
    task->SetState(state);
    EXPECT_FALSE(weak_task);
  }

  // `State::kComplete` with non-OK net error is also rejected.
  web::FakeDownloadTask* errored = StartInFlightVcardDownload();
  base::WeakPtr<web::DownloadTask> weak_errored = errored->GetWeakPtr();
  ASSERT_TRUE(weak_errored);
  errored->SetResponseData(LoadSampleVcardData());
  errored->SetErrorCode(net::ERR_FAILED);
  errored->SetDone(true);
  EXPECT_FALSE(weak_errored);

  // Empty response data is dropped instead of forwarded.
  web::FakeDownloadTask* empty = StartInFlightVcardDownload();
  empty->SetResponseData([NSData data]);
  empty->SetDone(true);

  // Non-empty malformed vCard data is dropped and resets processing state.
  web::FakeDownloadTask* malformed = StartInFlightVcardDownload();
  malformed->SetResponseData(
      [@"not a vcard" dataUsingEncoding:NSUTF8StringEncoding]);
  malformed->SetDone(true);

  FlushPendingTasks();
  EXPECT_OCMOCK_VERIFY(mock_handler);

  VerifyValidVcardDownload(kVcardMimeType);
}

// Tests that starting a second vCard download cancels and replaces the active
// in-flight task, and new downloads are dropped while background parsing is in
// progress.
TEST_F(VcardTabHelperTest, ConcurrentDownloadReplacesActiveTask) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  web::FakeDownloadTask* first = StartInFlightVcardDownload();
  base::WeakPtr<web::DownloadTask> weak_first = first->GetWeakPtr();
  DownloadCancellationObserver first_observer(first);
  ASSERT_TRUE(weak_first);

  web::FakeDownloadTask* second = StartInFlightVcardDownload();
  base::WeakPtr<web::DownloadTask> weak_second = second->GetWeakPtr();
  EXPECT_TRUE(first_observer.cancelled());
  EXPECT_FALSE(weak_first);
  ASSERT_TRUE(weak_second);

  OCMExpect([mock_handler openVcardContact:OCMOCK_ANY forWebState:&web_state_]);
  second->SetResponseData(LoadSampleVcardData());
  second->SetDone(true);

  // A third download arriving while off-main-thread parsing is active is
  // dropped so multiple concurrent tasks do not queue up.
  auto while_parsing =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  base::WeakPtr<web::DownloadTask> weak_while_parsing =
      while_parsing->GetWeakPtr();
  tab_helper()->Download(std::move(while_parsing));
  EXPECT_FALSE(weak_while_parsing);

  FlushPendingTasks();
  EXPECT_OCMOCK_VERIFY(mock_handler);

  // After parsing finishes, a subsequent download is accepted again.
  EXPECT_TRUE(StartInFlightVcardDownload()->GetWeakPtr());
}

// Tests that cross-document navigation or hiding the tab during background
// parsing discards the stale contact callback, keeps dropping overlapping
// downloads until the in-flight parse exits, and re-enables downloads after.
TEST_F(VcardTabHelperTest, CancelsBackgroundParsingOnNavigationOrHide) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  web::FakeDownloadTask* navigation_task = StartInFlightVcardDownload();
  navigation_task->SetResponseData(LoadSampleVcardData());
  navigation_task->SetDone(true);
  DispatchCrossDocumentNavigationStarted(&web_state_);

  // A download arriving after `DidStartNavigation()` while the prior parse is
  // still running must be dropped until the background callback returns.
  auto after_navigation =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  base::WeakPtr<web::DownloadTask> weak_after_navigation =
      after_navigation->GetWeakPtr();
  tab_helper()->Download(std::move(after_navigation));
  EXPECT_FALSE(weak_after_navigation);

  FlushPendingTasks();
  EXPECT_OCMOCK_VERIFY(mock_handler);

  web::FakeDownloadTask* hide_task = StartInFlightVcardDownload();
  hide_task->SetResponseData(LoadSampleVcardData());
  hide_task->SetDone(true);
  web_state_.WasHidden();
  // Show before flushing so the test verifies cancellation on `WasHidden()`
  // rather than the visibility check in `OnVcardParsed()`.
  web_state_.WasShown();
  FlushPendingTasks();
  EXPECT_OCMOCK_VERIFY(mock_handler);

  VerifyValidVcardDownload(kVcardMimeType);
}

// Tests that starting a second vCard download while a completed download's
// asynchronous response read is still pending drops the second download and
// completes the first.
TEST_F(VcardTabHelperTest, DropsConcurrentDownloadDuringPendingResponseRead) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  web::DownloadTask::ResponseDataReadCallback pending_read_callback;
  auto first =
      std::make_unique<DeferredResponseDataTask>(&pending_read_callback);
  DeferredResponseDataTask* first_ptr = first.get();
  tab_helper()->Download(std::move(first));
  first_ptr->TriggerComplete();
  ASSERT_TRUE(pending_read_callback);

  // A second download arriving while `first`'s `GetResponseData()` read is
  // still pending is dropped rather than queueing concurrent processing.
  auto second =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  base::WeakPtr<web::DownloadTask> weak_second = second->GetWeakPtr();
  tab_helper()->Download(std::move(second));
  EXPECT_FALSE(weak_second);

  // Completing `first`'s read parses and delivers its contact.
  OCMExpect([mock_handler openVcardContact:OCMOCK_ANY forWebState:&web_state_]);
  std::move(pending_read_callback).Run(LoadSampleVcardData());
  FlushPendingTasks();
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that cross-document navigation while `GetResponseData()` is pending
// keeps dropping overlapping downloads until the read replies, discards the
// stale payload, and re-enables subsequent downloads.
TEST_F(VcardTabHelperTest, CancelsPendingResponseReadOnNavigation) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  web::DownloadTask::ResponseDataReadCallback pending_read_callback;
  auto first =
      std::make_unique<DeferredResponseDataTask>(&pending_read_callback);
  DeferredResponseDataTask* first_ptr = first.get();
  tab_helper()->Download(std::move(first));
  first_ptr->TriggerComplete();
  ASSERT_TRUE(pending_read_callback);

  DispatchCrossDocumentNavigationStarted(&web_state_);

  auto during_read =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  base::WeakPtr<web::DownloadTask> weak_during_read = during_read->GetWeakPtr();
  tab_helper()->Download(std::move(during_read));
  EXPECT_FALSE(weak_during_read);

  std::move(pending_read_callback).Run(LoadSampleVcardData());
  FlushPendingTasks();
  EXPECT_OCMOCK_VERIFY(mock_handler);

  VerifyValidVcardDownload(kVcardMimeType);
}
