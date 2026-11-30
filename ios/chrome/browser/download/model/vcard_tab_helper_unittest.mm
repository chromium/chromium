// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/vcard_tab_helper.h"

#import "base/base_paths.h"
#import "base/files/file_path.h"
#import "base/memory/weak_ptr.h"
#import "base/path_service.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"
#import "ios/chrome/browser/download/model/download_test_util.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

char kUrl[] = "https://test.test/";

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

  std::string pass_data = testing::GetTestFileContents(testing::kVcardFilePath);
  NSData* data = [NSData dataWithBytes:pass_data.data()
                                length:pass_data.size()];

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

  std::string pass_data = testing::GetTestFileContents(testing::kVcardFilePath);
  NSData* data = [NSData dataWithBytes:pass_data.data()
                                length:pass_data.size()];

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
