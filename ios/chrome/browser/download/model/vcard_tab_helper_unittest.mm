// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/vcard_tab_helper.h"

#import "base/base_paths.h"
#import "base/files/file_path.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/notreached.h"
#import "base/observer_list.h"
#import "base/path_service.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"
#import "ios/chrome/browser/download/model/download_test_util.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/download/download_task_observer.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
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
  web::FakeDownloadTask* StartInFlightVcardDownload() {
    auto task =
        std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
    web::FakeDownloadTask* task_ptr = task.get();
    tab_helper()->Download(std::move(task));
    return task_ptr;
  }

  web::FakeWebState web_state_;
};

// Tests downloading a valid vcard file.
TEST_F(VcardTabHelperTest, ValidVcardFile) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kVcardMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  NSData* data = LoadSampleVcardData();

  // Verify that openVcardFromData was correctly dispatched.
  id mockHandler = OCMProtocolMock(@protocol(VcardTabHelperDelegate));
  tab_helper()->set_delegate(mockHandler);
  OCMExpect([mockHandler openVcardFromData:data]);

  task_ptr->SetResponseData(data);
  task_ptr->SetDone(true);

  EXPECT_OCMOCK_VERIFY(mockHandler);
}

// Tests downloading a valid vcard file with the older text/x-vcard MIME type.
TEST_F(VcardTabHelperTest, ValidXVcardFile) {
  auto task =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), kXVcardMimeType);
  web::FakeDownloadTask* task_ptr = task.get();
  tab_helper()->Download(std::move(task));

  NSData* data = LoadSampleVcardData();

  // Verify that openVcardFromData was correctly dispatched.
  id mockHandler = OCMProtocolMock(@protocol(VcardTabHelperDelegate));
  tab_helper()->set_delegate(mockHandler);
  OCMExpect([mockHandler openVcardFromData:data]);

  task_ptr->SetResponseData(data);
  task_ptr->SetDone(true);

  EXPECT_OCMOCK_VERIFY(mockHandler);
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

// Tests that starting a second vCard download cancels and replaces the active
// in-flight task.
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

  NSData* valid_data = LoadSampleVcardData();
  OCMExpect([mock_handler openVcardFromData:valid_data]);
  second->SetResponseData(valid_data);
  second->SetDone(true);

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that starting a second vCard download while a completed download's
// asynchronous response read is still pending cancels the superseded read.
TEST_F(VcardTabHelperTest, ConcurrentDownloadCancelsPendingResponseRead) {
  OCMockObject<VcardTabHelperDelegate>* mock_handler = InstallStrictDelegate();

  web::DownloadTask::ResponseDataReadCallback pending_read_callback;
  auto first =
      std::make_unique<DeferredResponseDataTask>(&pending_read_callback);
  DeferredResponseDataTask* first_ptr = first.get();
  tab_helper()->Download(std::move(first));
  first_ptr->TriggerComplete();
  ASSERT_TRUE(pending_read_callback);

  // Start a second download before `first`'s GetResponseData() callback runs.
  web::FakeDownloadTask* second = StartInFlightVcardDownload();

  // Completing `first`'s stale read must not invoke the delegate.
  std::move(pending_read_callback).Run(LoadSampleVcardData());
  EXPECT_OCMOCK_VERIFY(mock_handler);

  // Completing `second` delivers only the newer download's data.
  NSData* second_data = LoadSampleVcardData();
  OCMExpect([mock_handler openVcardFromData:second_data]);
  second->SetResponseData(second_data);
  second->SetDone(true);

  EXPECT_OCMOCK_VERIFY(mock_handler);
}
