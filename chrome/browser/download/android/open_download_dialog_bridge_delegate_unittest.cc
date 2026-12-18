// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/open_download_dialog_bridge_delegate.h"

#include <memory>
#include <string>

#include "chrome/test/base/testing_profile.h"
#include "components/download/public/common/mock_download_item.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::MockFunction;
using ::testing::ReturnRefOfCopy;

constexpr char kStaleGuid[] = "open-stale-guid";
constexpr char kTrackedGuid[] = "open-tracked-guid";

class ObservingMockDownloadItem : public download::MockDownloadItem {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
};

class OpenDownloadDialogBridgeDelegateTest : public testing::Test {
 public:
  OpenDownloadDialogBridgeDelegateTest() = default;
  ~OpenDownloadDialogBridgeDelegateTest() override = default;

 protected:
  // Calls CreateDialog() while keeping `item` tracked in `delegate`.
  // In unit_tests, OpenDownloadDialogBridge.java#showDialog may synchronously
  // call onCancel(guid) -> OnConfirmed(guid, false) when no PDF intent handlers
  // are installed. Returning a different GUID afterwards causes that
  // synchronous lookup to miss and models a dialog that is still pending.
  void CreateItemAndKeepTracked(OpenDownloadDialogBridgeDelegate* delegate,
                                download::MockDownloadItem* item,
                                const std::string& stale_guid,
                                const std::string& tracked_guid) {
    content::DownloadItemUtils::AttachInfoForTesting(item, &profile_,
                                                     /*web_contents=*/nullptr);
    EXPECT_CALL(*item, GetGuid())
        .WillOnce(ReturnRefOfCopy(stale_guid))
        .WillRepeatedly(ReturnRefOfCopy(tracked_guid));
    delegate->CreateDialog(item);
  }

  void CreateAndKeepTracked(OpenDownloadDialogBridgeDelegate* delegate) {
    CreateItemAndKeepTracked(delegate, &item_, kStaleGuid, kTrackedGuid);
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  ObservingMockDownloadItem item_;
};

TEST_F(OpenDownloadDialogBridgeDelegateTest,
       CreateDialog_DuplicateItem_Suppressed) {
  OpenDownloadDialogBridgeDelegate delegate;
  EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
  EXPECT_CALL(item_, OpenDownload()).Times(0);

  CreateAndKeepTracked(&delegate);
  // Second CreateDialog() for the already-tracked item must be a no-op (no
  // second AddObserver and no second Java showDialog call).
  delegate.CreateDialog(&item_);
}

TEST_F(OpenDownloadDialogBridgeDelegateTest,
       OnConfirmed_Accepted_RemovesObserverAndOpensDownload) {
  OpenDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, OpenDownload()).Times(1);
  }

  CreateAndKeepTracked(&delegate);
  delegate.OnConfirmed(kTrackedGuid, /*accepted=*/true);
}

TEST_F(OpenDownloadDialogBridgeDelegateTest,
       OnConfirmed_Rejected_RemovesObserverWithoutOpeningDownload) {
  OpenDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
  }
  EXPECT_CALL(item_, OpenDownload()).Times(0);

  CreateAndKeepTracked(&delegate);
  delegate.OnConfirmed(kTrackedGuid, /*accepted=*/false);
  // Item is no longer tracked, so a subsequent OnConfirmed is a no-op.
  delegate.OnConfirmed(kTrackedGuid, /*accepted=*/true);
}

TEST_F(OpenDownloadDialogBridgeDelegateTest, OnConfirmed_UnknownGuid_IsNoOp) {
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);
  EXPECT_CALL(item_, OpenDownload()).Times(0);

  OpenDownloadDialogBridgeDelegate delegate;
  delegate.OnConfirmed("unknown-guid", /*accepted=*/true);
  delegate.OnConfirmed("unknown-guid", /*accepted=*/false);
}

TEST_F(
    OpenDownloadDialogBridgeDelegateTest,
    OnDownloadDestroyed_TrackedItem_RemovesObserverAndSubsequentOnConfirmedIsNoOp) {
  OpenDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
  }
  EXPECT_CALL(item_, OpenDownload()).Times(0);

  CreateAndKeepTracked(&delegate);
  delegate.OnDownloadDestroyed(&item_);
  delegate.OnConfirmed(kTrackedGuid, /*accepted=*/true);
}

TEST_F(OpenDownloadDialogBridgeDelegateTest,
       OnDownloadDestroyed_UntrackedItem_IsNoOp) {
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);

  OpenDownloadDialogBridgeDelegate delegate;
  delegate.OnDownloadDestroyed(&item_);
}

TEST_F(OpenDownloadDialogBridgeDelegateTest,
       MultipleTrackedItems_ConfirmingOneLeavesOtherObservedUntilDestruction) {
  ObservingMockDownloadItem second_item;
  MockFunction<void()> after_confirm_first;
  OpenDownloadDialogBridgeDelegate delegate;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(second_item, AddObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&delegate)).Times(1);
    EXPECT_CALL(item_, OpenDownload()).Times(1);
    EXPECT_CALL(after_confirm_first, Call()).Times(1);
    EXPECT_CALL(second_item, RemoveObserver(&delegate)).Times(1);
  }
  EXPECT_CALL(second_item, OpenDownload()).Times(0);

  CreateAndKeepTracked(&delegate);
  CreateItemAndKeepTracked(&delegate, &second_item, "open-stale-guid-2",
                           "open-tracked-guid-2");
  delegate.OnConfirmed(kTrackedGuid, /*accepted=*/true);
  after_confirm_first.Call();
}

TEST_F(OpenDownloadDialogBridgeDelegateTest,
       RealMockDownloadItem_DestroyedWhileTracked_UnregistersCleanly) {
  auto real_item = std::make_unique<download::MockDownloadItem>();
  EXPECT_CALL(*real_item, OpenDownload()).Times(0);

  OpenDownloadDialogBridgeDelegate delegate;
  CreateItemAndKeepTracked(&delegate, real_item.get(), kStaleGuid,
                           kTrackedGuid);
  real_item.reset();
  delegate.OnConfirmed(kTrackedGuid, /*accepted=*/true);
}

}  // namespace
