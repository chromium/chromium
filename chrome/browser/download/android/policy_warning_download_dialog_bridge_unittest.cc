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
using ::testing::MockFunction;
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

  // Calls Show() while keeping `item` tracked in `bridge`.
  // WindowAndroid::CreateForTesting() has no ModalDialogManagerHolder Activity,
  // so PolicyWarningDownloadDialogBridge.java#showDialog synchronously calls
  // onCancel() -> Cancelled() with the GUID read in Show(). Returning a
  // different GUID afterwards causes the synchronous Cancelled() lookup to miss
  // and models a dialog that is still pending.
  void ShowItemAndKeepTracked(PolicyWarningDownloadDialogBridge* bridge,
                              download::MockDownloadItem* item,
                              ui::WindowAndroid* window,
                              const std::string& stale_guid,
                              const std::string& tracked_guid) {
    EXPECT_CALL(*item, GetGuid())
        .WillOnce(ReturnRefOfCopy(stale_guid))
        .WillRepeatedly(ReturnRefOfCopy(tracked_guid));
    EXPECT_CALL(*item, GetFileNameToReportUser())
        .WillRepeatedly(
            Return(base::FilePath(FILE_PATH_LITERAL("secret.pdf"))));
    bridge->Show(item, window);
  }

  void ShowAndKeepTracked(PolicyWarningDownloadDialogBridge* bridge,
                          ui::WindowAndroid* window) {
    ShowItemAndKeepTracked(bridge, &item_, window, kStaleGuid, kTrackedGuid);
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

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       MultipleTrackedItems_AcceptingOneLeavesOtherObservedUntilDestruction) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  ObservingMockDownloadItem second_item;
  MockFunction<void()> after_accept_first;
  PolicyWarningDownloadDialogBridge bridge;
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

  ShowAndKeepTracked(&bridge, window->get());
  ShowItemAndKeepTracked(&bridge, &second_item, window->get(),
                         "policy-stale-guid-2", "policy-tracked-guid-2");
  bridge.Accepted(base::android::AttachCurrentThread(), kTrackedGuid);
  after_accept_first.Call();
}

TEST_F(PolicyWarningDownloadDialogBridgeTest,
       RealMockDownloadItem_DestroyedWhileTracked_UnregistersCleanly) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();

  auto real_item = std::make_unique<download::MockDownloadItem>();
  EXPECT_CALL(*real_item, ValidateDangerousDownload()).Times(0);

  PolicyWarningDownloadDialogBridge bridge;
  ShowItemAndKeepTracked(&bridge, real_item.get(), window->get(), kStaleGuid,
                         kTrackedGuid);
  real_item.reset();
  bridge.Accepted(base::android::AttachCurrentThread(), kTrackedGuid);
}

}  // namespace
