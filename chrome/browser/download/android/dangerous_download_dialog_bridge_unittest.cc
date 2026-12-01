// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/dangerous_download_dialog_bridge.h"

#include <string>

#include "base/files/file_path.h"
#include "components/download/public/common/mock_download_item.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using ::testing::Return;
using ::testing::ReturnRefOfCopy;

class DangerousDownloadDialogBridgeTest : public testing::Test {
 public:
  DangerousDownloadDialogBridgeTest() = default;
  ~DangerousDownloadDialogBridgeTest() override = default;

 protected:
  download::MockDownloadItem item_;
};

TEST_F(DangerousDownloadDialogBridgeTest, Show_NullWindowAndroid_QueuesDialog) {
  std::string guid = "test-guid";

  EXPECT_CALL(item_, IsDone()).WillRepeatedly(Return(false));
  EXPECT_CALL(item_, GetGuid()).WillRepeatedly(ReturnRefOfCopy(guid));
  EXPECT_CALL(item_, GetFileNameToReportUser())
      .WillRepeatedly(Return(base::FilePath(FILE_PATH_LITERAL("test.apk"))));
  EXPECT_CALL(item_, GetTotalBytes()).WillRepeatedly(Return(1024));
  EXPECT_CALL(item_, GetTabUrl())
      .WillRepeatedly(ReturnRefOfCopy(GURL("https://tab.example.com/path")));
  EXPECT_CALL(item_, IsDangerous()).WillRepeatedly(Return(true));
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(1);

  DangerousDownloadDialogBridge bridge;
  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted(guid);
}
