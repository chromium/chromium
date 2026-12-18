// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/dangerous_download_dialog_bridge.h"

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "components/download/public/common/mock_download_item.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::MockFunction;
using ::testing::Return;
using ::testing::ReturnRefOfCopy;

class ObservingMockDownloadItem : public download::MockDownloadItem {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
};

class DangerousDownloadDialogBridgeTest : public testing::Test {
 public:
  DangerousDownloadDialogBridgeTest() = default;
  ~DangerousDownloadDialogBridgeTest() override = default;

 protected:
  void ConfigureDownloadItem(download::MockDownloadItem& item,
                             const std::string& guid,
                             bool is_done = false,
                             bool is_dangerous = true) {
    EXPECT_CALL(item, IsDone()).WillRepeatedly(Return(is_done));
    EXPECT_CALL(item, GetGuid()).WillRepeatedly(ReturnRefOfCopy(guid));
    EXPECT_CALL(item, GetFileNameToReportUser())
        .WillRepeatedly(Return(base::FilePath(FILE_PATH_LITERAL("test.apk"))));
    EXPECT_CALL(item, GetTotalBytes()).WillRepeatedly(Return(1024));
    EXPECT_CALL(item, GetTabUrl())
        .WillRepeatedly(ReturnRefOfCopy(GURL("https://tab.example.com/path")));
    EXPECT_CALL(item, IsDangerous()).WillRepeatedly(Return(is_dangerous));
  }

  void ConfigureMockItem(const std::string& guid,
                         bool is_done = false,
                         bool is_dangerous = true) {
    ConfigureDownloadItem(item_, guid, is_done, is_dangerous);
  }

  ObservingMockDownloadItem item_;
};

TEST_F(DangerousDownloadDialogBridgeTest, Show_NullWindowAndroid_QueuesDialog) {
  const std::string guid = "test-guid";
  ConfigureMockItem(guid);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(1);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest, Show_DoneItem_IsNoOp) {
  const std::string guid = "done-guid";
  ConfigureMockItem(guid, /*is_done=*/true);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(_)).Times(0);
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest, Show_DuplicateItem_Suppressed) {
  const std::string guid = "duplicate-guid";
  ConfigureMockItem(guid);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(1);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       Accepted_NonDangerous_ConfirmsNonDangerousDownload) {
  const std::string guid = "non-dangerous-guid";
  ConfigureMockItem(guid, /*is_done=*/false, /*is_dangerous=*/false);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(1);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       Cancelled_RemovesObserverAndDoesNotValidateOrConfirm) {
  const std::string guid = "cancel-guid";
  ConfigureMockItem(guid);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Cancelled(guid);
  // Item is no longer tracked, so a subsequent Accepted is a no-op.
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       Cancelled_ItemBecameDone_RemovesObserver) {
  const std::string guid = "cancel-done-guid";
  bool is_done = false;
  ConfigureMockItem(guid);
  EXPECT_CALL(item_, IsDone()).WillRepeatedly([&is_done]() { return is_done; });

  // ScheduleRemoveDownloadItem() returns early when MockDownloadItem has no
  // BrowserContext/ProfileKey, so this test covers the IsDone() branch and
  // verifies observer cleanup without asserting removal scheduling.
  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  is_done = true;
  bridge.Cancelled(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       UnknownGuid_AcceptedAndCancelled_AreNoOps) {
  const std::string guid = "tracked-guid";
  ConfigureMockItem(guid);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted("unknown-guid");
  bridge.Cancelled("unknown-guid");
}

TEST_F(DangerousDownloadDialogBridgeTest,
       OnDownloadUpdated_Done_DismissesDialog) {
  const std::string guid = "updated-done-guid";
  bool is_done = false;
  ConfigureMockItem(guid);
  EXPECT_CALL(item_, IsDone()).WillRepeatedly([&is_done]() { return is_done; });

  DangerousDownloadDialogBridge bridge;
  MockFunction<void()> before_done;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(before_done, Call()).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  }
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.OnDownloadUpdated(&item_);
  before_done.Call();

  is_done = true;
  bridge.OnDownloadUpdated(&item_);
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       OnDownloadDestroyed_RemovesObserverAndSubsequentAcceptedIsNoOp) {
  const std::string guid = "destroyed-guid";
  ConfigureMockItem(guid);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);
  EXPECT_CALL(item_, ConfirmNonDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.OnDownloadDestroyed(&item_);
  bridge.Accepted(guid);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       Destructor_RemovesObserverForTrackedItems) {
  const std::string guid = "destructor-guid";
  ConfigureMockItem(guid);

  DangerousDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  bridge.Show(&item_, /*window_android=*/nullptr);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       MultipleTrackedItems_AcceptingOneLeavesOtherObservedUntilDestruction) {
  const std::string first_guid = "first-guid";
  const std::string second_guid = "second-guid";
  ConfigureMockItem(first_guid);

  ObservingMockDownloadItem second_item;
  ConfigureDownloadItem(second_item, second_guid);

  MockFunction<void()> after_accept_first;
  DangerousDownloadDialogBridge bridge;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(second_item, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, ValidateDangerousDownload()).Times(1);
    EXPECT_CALL(after_accept_first, Call()).Times(1);
    EXPECT_CALL(second_item, RemoveObserver(&bridge)).Times(1);
  }
  EXPECT_CALL(second_item, ValidateDangerousDownload()).Times(0);

  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Show(&second_item, /*window_android=*/nullptr);
  bridge.Accepted(first_guid);
  after_accept_first.Call();
}

TEST_F(DangerousDownloadDialogBridgeTest,
       OnDownloadDestroyed_UntrackedItem_IsNoOp) {
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);

  DangerousDownloadDialogBridge bridge;
  bridge.OnDownloadDestroyed(&item_);
}

TEST_F(DangerousDownloadDialogBridgeTest,
       RealMockDownloadItem_DestroyedWhileTracked_UnregistersCleanly) {
  const std::string guid = "real-destroyed-guid";
  auto real_item = std::make_unique<download::MockDownloadItem>();
  ConfigureDownloadItem(*real_item, guid);
  EXPECT_CALL(*real_item, ValidateDangerousDownload()).Times(0);

  DangerousDownloadDialogBridge bridge;
  bridge.Show(real_item.get(), /*window_android=*/nullptr);
  real_item.reset();
  bridge.Accepted(guid);
}

}  // namespace
