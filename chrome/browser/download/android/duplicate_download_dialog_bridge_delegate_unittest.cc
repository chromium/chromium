// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/duplicate_download_dialog_bridge_delegate.h"

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/download/download_confirmation_result.h"
#include "chrome/test/base/testing_profile.h"
#include "components/download/public/common/mock_download_item.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/selected_file_info.h"

namespace {

using ::testing::_;
using ::testing::Expectation;
using ::testing::InSequence;
using ::testing::MockFunction;
using ::testing::Return;
using ::testing::ReturnRefOfCopy;

constexpr char kFirstGuid[] = "duplicate-first-guid";
constexpr char kSecondGuid[] = "duplicate-second-guid";

class ObservingMockDownloadItem : public download::MockDownloadItem {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
};

class DuplicateDownloadDialogBridgeDelegateTest : public testing::Test {
 public:
  DuplicateDownloadDialogBridgeDelegateTest() = default;
  ~DuplicateDownloadDialogBridgeDelegateTest() override = default;

  void SetUp() override {
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  }

  void TearDown() override { web_contents_.reset(); }

 protected:
  void ConfigureItem(download::MockDownloadItem& item,
                     const std::string& guid) {
    EXPECT_CALL(item, GetGuid()).WillRepeatedly(ReturnRefOfCopy(guid));
    EXPECT_CALL(item, GetTotalBytes()).WillRepeatedly(Return(2048));
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  ObservingMockDownloadItem item_;
};

TEST_F(DuplicateDownloadDialogBridgeDelegateTest,
       CreateDialog_DuplicateItem_Suppressed) {
  ConfigureItem(item_, kFirstGuid);
  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      first_callback;
  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      second_callback;

  DuplicateDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
    EXPECT_CALL(first_callback, Run(DownloadConfirmationResult::CANCELED, _))
        .Times(1);
  }
  EXPECT_CALL(second_callback, Run(_, _)).Times(0);

  const base::FilePath file_path(FILE_PATH_LITERAL("/tmp/duplicate.pdf"));
  delegate.CreateDialog(&item_, file_path, web_contents_.get(),
                        first_callback.Get());
  // Second CreateDialog() for the already-tracked item must be a no-op (no
  // second AddObserver and no second posted callback).
  delegate.CreateDialog(&item_, file_path, web_contents_.get(),
                        second_callback.Get());
  task_environment_.RunUntilIdle();
}

TEST_F(DuplicateDownloadDialogBridgeDelegateTest,
       OnConfirmed_Canceled_RemovesObserverAndInvokesCallback) {
  ConfigureItem(item_, kFirstGuid);
  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      callback;

  DuplicateDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
    EXPECT_CALL(callback, Run(DownloadConfirmationResult::CANCELED, _))
        .Times(1);
  }

  // Test WebContents has no TopLevelNativeWindow, so
  // DuplicateDownloadDialogBridge::Show posts OnConfirmed(..., false)
  // asynchronously and keeps the item tracked until RunUntilIdle().
  delegate.CreateDialog(&item_, base::FilePath(FILE_PATH_LITERAL("/tmp/a.pdf")),
                        web_contents_.get(), callback.Get());
  task_environment_.RunUntilIdle();
}

TEST_F(DuplicateDownloadDialogBridgeDelegateTest,
       OnConfirmed_UnknownGuid_IsNoOp) {
  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      callback;
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);
  EXPECT_CALL(callback, Run(_, _)).Times(0);

  DuplicateDownloadDialogBridgeDelegate delegate;
  delegate.OnConfirmed("unknown-guid",
                       base::FilePath(FILE_PATH_LITERAL("/tmp/unknown.pdf")),
                       callback.Get(), /*accepted=*/false);
}

TEST_F(
    DuplicateDownloadDialogBridgeDelegateTest,
    OnDownloadDestroyed_TrackedItem_RemovesObserverAndSubsequentOnConfirmedIsNoOp) {
  ConfigureItem(item_, kFirstGuid);
  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      callback;

  DuplicateDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
  }
  EXPECT_CALL(callback, Run(_, _)).Times(0);

  delegate.CreateDialog(&item_, base::FilePath(FILE_PATH_LITERAL("/tmp/b.pdf")),
                        web_contents_.get(), callback.Get());
  delegate.OnDownloadDestroyed(&item_);
  // Pump the posted OnConfirmed callback; the item was already removed so it
  // must be a no-op and not invoke `callback`.
  task_environment_.RunUntilIdle();
}

TEST_F(DuplicateDownloadDialogBridgeDelegateTest,
       OnDownloadDestroyed_UntrackedItem_IsNoOp) {
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);

  DuplicateDownloadDialogBridgeDelegate delegate;
  delegate.OnDownloadDestroyed(&item_);
}

TEST_F(DuplicateDownloadDialogBridgeDelegateTest,
       Destructor_RemovesObserversForMultipleTrackedItemsAndCancelsCallbacks) {
  ConfigureItem(item_, kFirstGuid);
  ObservingMockDownloadItem second_item;
  ConfigureItem(second_item, kSecondGuid);

  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      first_callback;
  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      second_callback;
  MockFunction<void()> before_destroy;

  EXPECT_CALL(first_callback, Run(_, _)).Times(0);
  EXPECT_CALL(second_callback, Run(_, _)).Times(0);

  {
    DuplicateDownloadDialogBridgeDelegate delegate;
    Expectation add_first = EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    Expectation add_second =
        EXPECT_CALL(second_item, AddObserver(&delegate)).Times(1);
    Expectation before = EXPECT_CALL(before_destroy, Call())
                             .Times(1)
                             .After(add_first, add_second);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1).After(before);
    EXPECT_CALL(second_item, RemoveObserver(&delegate)).Times(1).After(before);

    delegate.CreateDialog(&item_,
                          base::FilePath(FILE_PATH_LITERAL("/tmp/first.pdf")),
                          web_contents_.get(), first_callback.Get());
    delegate.CreateDialog(&second_item,
                          base::FilePath(FILE_PATH_LITERAL("/tmp/second.pdf")),
                          web_contents_.get(), second_callback.Get());
    before_destroy.Call();
  }

  // Pending callbacks posted by CreateDialog must be cancelled by weak_factory_
  // destruction and must not fire when the task queue drains.
  task_environment_.RunUntilIdle();
}

TEST_F(DuplicateDownloadDialogBridgeDelegateTest,
       RealMockDownloadItem_DestroyedWhileTracked_UnregistersCleanly) {
  auto real_item = std::make_unique<download::MockDownloadItem>();
  ConfigureItem(*real_item, kFirstGuid);

  base::MockCallback<DownloadTargetDeterminerDelegate::ConfirmationCallback>
      callback;
  EXPECT_CALL(callback, Run(_, _)).Times(0);

  DuplicateDownloadDialogBridgeDelegate delegate;
  delegate.CreateDialog(real_item.get(),
                        base::FilePath(FILE_PATH_LITERAL("/tmp/real.pdf")),
                        web_contents_.get(), callback.Get());
  real_item.reset();
  task_environment_.RunUntilIdle();
}

}  // namespace
