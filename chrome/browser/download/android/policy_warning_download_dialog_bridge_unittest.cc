// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/policy_warning_download_dialog_bridge.h"

#include <memory>
#include <string>

#include "base/android/jni_android.h"
#include "base/files/file_path.h"
#include "components/download/public/common/mock_download_item.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"

namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::Return;
using ::testing::ReturnRefOfCopy;

constexpr char kStaleGuid[] = "policy-stale-guid";
constexpr char kTrackedGuid[] = "policy-tracked-guid";

class ObservingMockDownloadItem : public download::MockDownloadItem {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
};

class PolicyWarningDownloadDialogBridgeTest : public testing::Test {
 public:
  PolicyWarningDownloadDialogBridgeTest() = default;
  ~PolicyWarningDownloadDialogBridgeTest() override = default;

 protected:
  void ConfigureMockItem(const std::string& guid) {
    EXPECT_CALL(item_, GetGuid()).WillRepeatedly(ReturnRefOfCopy(guid));
    EXPECT_CALL(item_, GetFileNameToReportUser())
        .WillRepeatedly(
            Return(base::FilePath(FILE_PATH_LITERAL("secret.pdf"))));
  }

  // Calls Show() while keeping `item_` tracked in `bridge`.
  // WindowAndroid::CreateForTesting() has no ModalDialogManagerHolder Activity,
  // so PolicyWarningDownloadDialogBridge.java#showDialog synchronously calls
  // onCancel() -> Cancelled() with the GUID read in Show(). Returning a
  // different GUID afterwards causes the synchronous Cancelled() lookup to miss
  // and models a dialog that is still pending.
  void ShowAndKeepTracked(PolicyWarningDownloadDialogBridge* bridge,
                          ui::WindowAndroid* window) {
    EXPECT_CALL(item_, GetGuid())
        .WillOnce(ReturnRefOfCopy(std::string(kStaleGuid)))
        .WillRepeatedly(ReturnRefOfCopy(std::string(kTrackedGuid)));
    EXPECT_CALL(item_, GetFileNameToReportUser())
        .WillRepeatedly(
            Return(base::FilePath(FILE_PATH_LITERAL("secret.pdf"))));
    bridge->Show(&item_, window);
  }

  ObservingMockDownloadItem item_;
};

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       Show_NullWindowAndroid_DoesNotObserveOrTrack) {
  const std::string guid = "policy-null-window-guid";
  ConfigureMockItem(guid);

  // ScheduleRemoveDownloadItem() returns early when MockDownloadItem has no
  // BrowserContext/ProfileKey, so this test verifies only that the item is
  // neither observed nor tracked.
  EXPECT_CALL(item_, AddObserver(_)).Times(0);
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  PolicyWarningDownloadDialogBridge bridge;
  bridge.Show(&item_, /*window_android=*/nullptr);
  bridge.Accepted(base::android::AttachCurrentThread(), guid);
}

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       Show_WindowWithoutModalDialogActivity_JavaCancelsSynchronously) {
  const std::string guid = "policy-cancel-guid";
  ConfigureMockItem(guid);

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  PolicyWarningDownloadDialogBridge bridge;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  }
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  // WindowAndroid::CreateForTesting() has no ModalDialogManagerHolder Activity,
  // so PolicyWarningDownloadDialogBridge.java#showDialog synchronously calls
  // onCancel(), which invokes Cancelled() and removes the observer.
  bridge.Show(&item_, window->get());
  bridge.Accepted(base::android::AttachCurrentThread(), guid);
}

TEST_F(PolicyWarningDownloadDialogBridgeTest, Show_DuplicateItem_Suppressed) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  PolicyWarningDownloadDialogBridge bridge;
  EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  ShowAndKeepTracked(&bridge, window->get());
  // Second Show() for the already-tracked item must be a no-op (no second
  // AddObserver and no second Java showDialog call).
  bridge.Show(&item_, window->get());
}

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       Accepted_TrackedItem_RemovesObserverAndValidates) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  PolicyWarningDownloadDialogBridge bridge;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, ValidateDangerousDownload()).Times(1);
  }

  ShowAndKeepTracked(&bridge, window->get());
  bridge.Accepted(base::android::AttachCurrentThread(), kTrackedGuid);
}

TEST_F(
    PolicyWarningDownloadDialogBridgeTest,
    OnDownloadDestroyed_TrackedItem_RemovesObserverAndSubsequentAcceptedIsNoOp) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  PolicyWarningDownloadDialogBridge bridge;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  }
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  ShowAndKeepTracked(&bridge, window->get());
  bridge.OnDownloadDestroyed(&item_);
  bridge.Accepted(base::android::AttachCurrentThread(), kTrackedGuid);
}

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       Destructor_RemovesObserverForTrackedItems) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  PolicyWarningDownloadDialogBridge bridge;
  {
    InSequence seq;
    EXPECT_CALL(item_, AddObserver(&bridge)).Times(1);
    EXPECT_CALL(item_, RemoveObserver(&bridge)).Times(1);
  }
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  ShowAndKeepTracked(&bridge, window->get());
}

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       UnknownGuid_AcceptedAndCancelled_AreNoOps) {
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);
  EXPECT_CALL(item_, ValidateDangerousDownload()).Times(0);

  PolicyWarningDownloadDialogBridge bridge;
  JNIEnv* env = base::android::AttachCurrentThread();
  bridge.Accepted(env, "unknown-guid");
  bridge.Cancelled(env, "unknown-guid");
}

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       OnDownloadDestroyed_UntrackedItem_IsNoOp) {
  EXPECT_CALL(item_, RemoveObserver(_)).Times(0);

  PolicyWarningDownloadDialogBridge bridge;
  bridge.OnDownloadDestroyed(&item_);
}

}  // namespace
