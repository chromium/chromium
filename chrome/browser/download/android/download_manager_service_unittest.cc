// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/download_manager_service.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "chrome/browser/android/profile_key_startup_accessor.h"
#include "chrome/browser/download/android/download_open_source.h"
#include "chrome/browser/download/download_manager_utils.h"
#include "chrome/browser/download/offline_item_utils.h"
#include "chrome/browser/download/simple_download_manager_coordinator_factory.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/download/public/common/all_download_event_notifier.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/download/public/common/simple_download_manager_coordinator.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_download_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/download/android/jni_headers/DownloadInfo_jni.h"

using ::testing::_;
using ::testing::Contains;
using ::testing::Ne;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::Return;
using ::testing::ReturnRefOfCopy;

class DownloadManagerServiceTest : public testing::Test {
 public:
  DownloadManagerServiceTest()
      : coordinator_(base::NullCallback()),
        service_(std::make_unique<DownloadManagerService>()),
        success_(false) {
    ON_CALL(manager_, GetDownloadByGuid(_))
        .WillByDefault(::testing::Invoke(
            this, &DownloadManagerServiceTest::GetDownloadByGuid));
    coordinator_.SetSimpleDownloadManager(&manager_, false);
    service_->UpdateCoordinator(&coordinator_, profile_.GetProfileKey());
  }

  DownloadManagerServiceTest(const DownloadManagerServiceTest&) = delete;
  DownloadManagerServiceTest& operator=(const DownloadManagerServiceTest&) =
      delete;

  void TearDown() override {
    coordinator_.GetNotifier()->RemoveObserver(service_.get());
    DetachCoordinators(service_.get());
    FlushUiTaskRunner();
    service_.reset();
  }

  static void FlushUiTaskRunner() {
    base::RunLoop flush_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_loop.QuitClosure());
    flush_loop.Run();
  }

  void OnResumptionDone(bool success) {
    success_ = success;
    run_loop_.Quit();
  }

  void StartDownload(std::string download_guid) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    service_->set_resume_callback_for_testing(base::BindOnce(
        &DownloadManagerServiceTest::OnResumptionDone, base::Unretained(this)));
    service_->ResumeDownload(env, download_guid, profile_.GetProfileKey());
    EXPECT_FALSE(success_);
    service_->OnDownloadsInitialized(&coordinator_, false);
    run_loop_.Run();
  }

  void CreateDownloadItem(bool can_resume) {
    download_ = std::make_unique<NiceMock<download::MockDownloadItem>>();
    ON_CALL(*download_, CanResume())
        .WillByDefault(::testing::Return(can_resume));
  }

  download::MockDownloadItem* AddDownloadItem(const std::string& guid,
                                              bool can_resume = true) {
    auto item = std::make_unique<NiceMock<download::MockDownloadItem>>();
    ON_CALL(*item, CanResume()).WillByDefault(::testing::Return(can_resume));
    ON_CALL(*item, GetGuid()).WillByDefault(::testing::ReturnRefOfCopy(guid));
    download::MockDownloadItem* raw_item = item.get();
    downloads_[guid] = std::move(item);
    return raw_item;
  }

  void FinishInitialization(bool active_downloads_only) {
    service_->OnDownloadsInitialized(&coordinator_, active_downloads_only);
    base::RunLoop().RunUntilIdle();
  }

  using DownloadAction = DownloadManagerService::DownloadAction;

  bool is_manager_initialized() const {
    return service_->is_manager_initialized_;
  }
  bool is_pending_downloads_loaded() const {
    return service_->is_pending_downloads_loaded_;
  }
  DownloadManagerService::PendingDownloadActions& pending_actions() {
    return service_->pending_actions_;
  }
  DownloadManagerService::Coordinators& coordinators() {
    return service_->coordinators_;
  }
  void SetResumeCallback(DownloadManagerService::ResumeCallback cb) {
    service_->set_resume_callback_for_testing(std::move(cb));
  }
  std::vector<raw_ptr<ProfileKey>>& pending_get_downloads_profiles() {
    return service_->profiles_with_pending_get_downloads_actions_;
  }
  void UpdateCoordinatorForTest(
      download::SimpleDownloadManagerCoordinator* coordinator,
      ProfileKey* profile_key) {
    service_->UpdateCoordinator(coordinator, profile_key);
  }
  content::DownloadManager* GetDownloadManagerForTest(ProfileKey* profile_key) {
    return service_->GetDownloadManager(profile_key);
  }
  static void DetachCoordinators(DownloadManagerService* service) {
    for (auto& [profile_key, coordinator] : service->coordinators_) {
      coordinator->GetNotifier()->RemoveObserver(service);
    }
    service->coordinators_.clear();
  }
  static bool IsPendingDownloadsLoaded(const DownloadManagerService* service) {
    return service->is_pending_downloads_loaded_;
  }
  static const DownloadManagerService::Coordinators& GetCoordinators(
      const DownloadManagerService* service) {
    return service->coordinators_;
  }

 protected:
  download::DownloadItem* GetDownloadByGuid(const std::string& guid) {
    if (auto it = downloads_.find(guid); it != downloads_.end()) {
      return it->second.get();
    }
    return download_.get();
  }

  content::BrowserTaskEnvironment task_environment_;
  NiceMock<content::MockDownloadManager> manager_;
  download::SimpleDownloadManagerCoordinator coordinator_;
  std::unique_ptr<download::MockDownloadItem> download_;
  std::map<std::string, std::unique_ptr<download::MockDownloadItem>> downloads_;
  TestingProfile profile_;
  std::unique_ptr<DownloadManagerService> service_;
  bool success_;
  base::RunLoop run_loop_;
};

// Test that resumption succeeds if the download item is found and can be
// resumed.
TEST_F(DownloadManagerServiceTest, ResumptionWithResumableItem) {
  CreateDownloadItem(true);
  StartDownload("0000");
  EXPECT_TRUE(success_);
}

// Test that resumption fails if the target download item is not resumable.
TEST_F(DownloadManagerServiceTest, ResumptionWithNonResumableItem) {
  CreateDownloadItem(false);
  StartDownload("0000");
  EXPECT_FALSE(success_);
}

// Test that resumption fails if no download item matches the GUID.
TEST_F(DownloadManagerServiceTest, ResumptionWithMissingItem) {
  StartDownload("missing-guid");
  EXPECT_FALSE(success_);
}

// Test that ResumeDownload executes immediately after active downloads load
// without waiting for full manager initialization.
TEST_F(DownloadManagerServiceTest, DirectResumeAfterPendingDownloadsLoaded) {
  download::MockDownloadItem* item = AddDownloadItem("resume-direct");
  FinishInitialization(/*active_downloads_only=*/true);
  EXPECT_TRUE(is_pending_downloads_loaded());
  EXPECT_FALSE(is_manager_initialized());

  JNIEnv* env = jni_zero::AttachCurrentThread();

  bool resume_succeeded = false;
  SetResumeCallback(base::BindOnce(
      [](bool* out, bool result) { *out = result; }, &resume_succeeded));
  EXPECT_CALL(*item, Resume(/*user_resume=*/true)).Times(1);

  service_->ResumeDownload(env, "resume-direct", profile_.GetProfileKey());
  EXPECT_TRUE(resume_succeeded);
  EXPECT_TRUE(pending_actions().empty());
}

// Test that PauseDownload queues before initialization and replays when active
// downloads finish loading.
TEST_F(DownloadManagerServiceTest, PauseDownloadQueuedAndReplayed) {
  download::MockDownloadItem* item = AddDownloadItem("pause-queued");
  JNIEnv* env = jni_zero::AttachCurrentThread();

  EXPECT_CALL(*item, Pause()).Times(0);
  service_->PauseDownload(env, "pause-queued", profile_.GetProfileKey());
  EXPECT_THAT(pending_actions(),
              Contains(Pair("pause-queued", DownloadAction::PAUSE)));
  testing::Mock::VerifyAndClearExpectations(item);

  EXPECT_CALL(*item, Pause()).Times(1);
  FinishInitialization(/*active_downloads_only=*/true);
  EXPECT_TRUE(pending_actions().empty());
}

// Test that PauseDownload executes immediately once pending downloads are
// loaded and safely ignores missing items.
TEST_F(DownloadManagerServiceTest, PauseDownloadDirectAndMissingItem) {
  download::MockDownloadItem* item = AddDownloadItem("pause-direct");
  FinishInitialization(/*active_downloads_only=*/true);

  JNIEnv* env = jni_zero::AttachCurrentThread();

  EXPECT_CALL(*item, Pause()).Times(1);
  service_->PauseDownload(env, "pause-direct", profile_.GetProfileKey());
  service_->PauseDownload(env, "missing-guid", profile_.GetProfileKey());
}

// Test that CancelDownload queues before initialization and replays on
// initialization.
TEST_F(DownloadManagerServiceTest, CancelDownloadQueuedAndReplayed) {
  download::MockDownloadItem* item = AddDownloadItem("cancel-queued");
  JNIEnv* env = jni_zero::AttachCurrentThread();

  EXPECT_CALL(*item, Cancel(_)).Times(0);
  service_->CancelDownload(env, "cancel-queued", profile_.GetProfileKey());
  EXPECT_THAT(pending_actions(),
              Contains(Pair("cancel-queued", DownloadAction::CANCEL)));
  testing::Mock::VerifyAndClearExpectations(item);

  EXPECT_CALL(*item, Cancel(/*user_cancel=*/true)).Times(1);
  FinishInitialization(/*active_downloads_only=*/false);
  EXPECT_TRUE(pending_actions().empty());
}

// Test that CancelDownload executes immediately once pending downloads are
// loaded and safely ignores missing items.
TEST_F(DownloadManagerServiceTest, CancelDownloadDirectAndMissingItem) {
  download::MockDownloadItem* item = AddDownloadItem("cancel-direct");
  FinishInitialization(/*active_downloads_only=*/true);

  JNIEnv* env = jni_zero::AttachCurrentThread();

  EXPECT_CALL(*item, Cancel(/*user_cancel=*/true)).Times(1);
  service_->CancelDownload(env, "cancel-direct", profile_.GetProfileKey());
  service_->CancelDownload(env, "missing-guid", profile_.GetProfileKey());
}

// Test that RemoveDownload queues until full manager initialization, then
// executes directly and safely ignores missing items.
TEST_F(DownloadManagerServiceTest, RemoveDownloadQueuedUntilFullInit) {
  download::MockDownloadItem* item = AddDownloadItem("remove-item");
  JNIEnv* env = jni_zero::AttachCurrentThread();

  // Even after active_downloads_only loads, RemoveDownload requires full
  // manager initialization.
  FinishInitialization(/*active_downloads_only=*/true);
  EXPECT_CALL(*item, Remove()).Times(0);
  service_->RemoveDownload(env, "remove-item", profile_.GetProfileKey());
  EXPECT_THAT(pending_actions(),
              Contains(Pair("remove-item", DownloadAction::REMOVE)));
  testing::Mock::VerifyAndClearExpectations(item);

  // TODO(crbug.com/593219362): OnPendingDownloadsLoaded() hits NOTREACHED() in
  // download_manager_service.cc for queued REMOVE actions, so clearing
  // pending_actions_ here masks a real crash if RemoveDownload() is called
  // before full initialization. Remove this workaround once
  // OnPendingDownloadsLoaded() handles REMOVE.
  pending_actions().clear();
  FinishInitialization(/*active_downloads_only=*/false);
  EXPECT_TRUE(is_manager_initialized());

  EXPECT_CALL(*item, Remove()).Times(1);
  service_->RemoveDownload(env, "remove-item", profile_.GetProfileKey());
  service_->RemoveDownload(env, "missing-guid", profile_.GetProfileKey());
}

// Test that EnqueueDownloadAction coalesces conflicting pending actions per
// GUID according to priority: RESUME <-> PAUSE flip, while CANCEL/REMOVE
// override earlier actions and cannot be overridden by RESUME/PAUSE.
TEST_F(DownloadManagerServiceTest, EnqueueDownloadActionCoalescing) {
  download::MockDownloadItem* resume_then_pause = AddDownloadItem("guid-rp");
  download::MockDownloadItem* pause_then_resume = AddDownloadItem("guid-pr");
  download::MockDownloadItem* resume_then_cancel = AddDownloadItem("guid-rc");
  download::MockDownloadItem* cancel_then_resume = AddDownloadItem("guid-cr");
  download::MockDownloadItem* cancel_then_pause = AddDownloadItem("guid-cp");
  download::MockDownloadItem* pause_remove_cancel = AddDownloadItem("guid-prc");

  JNIEnv* env = jni_zero::AttachCurrentThread();
  ProfileKey* key = profile_.GetProfileKey();

  service_->ResumeDownload(env, "guid-rp", key);
  service_->PauseDownload(env, "guid-rp", key);

  service_->PauseDownload(env, "guid-pr", key);
  service_->ResumeDownload(env, "guid-pr", key);

  service_->ResumeDownload(env, "guid-rc", key);
  service_->CancelDownload(env, "guid-rc", key);

  service_->CancelDownload(env, "guid-cr", key);
  service_->ResumeDownload(env, "guid-cr", key);

  service_->CancelDownload(env, "guid-cp", key);
  service_->PauseDownload(env, "guid-cp", key);

  service_->PauseDownload(env, "guid-prc", key);
  service_->RemoveDownload(env, "guid-prc", key);
  service_->ResumeDownload(env, "guid-prc", key);
  service_->PauseDownload(env, "guid-prc", key);
  EXPECT_THAT(pending_actions(),
              Contains(Pair("guid-prc", DownloadAction::REMOVE)));
  service_->CancelDownload(env, "guid-prc", key);

  EXPECT_CALL(*resume_then_pause, Pause()).Times(1);
  EXPECT_CALL(*resume_then_pause, Resume(_)).Times(0);

  EXPECT_CALL(*pause_then_resume, Resume(/*user_resume=*/true)).Times(1);
  EXPECT_CALL(*pause_then_resume, Pause()).Times(0);

  EXPECT_CALL(*resume_then_cancel, Cancel(/*user_cancel=*/true)).Times(1);
  EXPECT_CALL(*resume_then_cancel, Resume(_)).Times(0);

  EXPECT_CALL(*cancel_then_resume, Cancel(/*user_cancel=*/true)).Times(1);
  EXPECT_CALL(*cancel_then_resume, Resume(_)).Times(0);

  EXPECT_CALL(*cancel_then_pause, Cancel(/*user_cancel=*/true)).Times(1);
  EXPECT_CALL(*cancel_then_pause, Pause()).Times(0);

  EXPECT_CALL(*pause_remove_cancel, Cancel(/*user_cancel=*/true)).Times(1);
  EXPECT_CALL(*pause_remove_cancel, Pause()).Times(0);

  FinishInitialization(/*active_downloads_only=*/false);
  EXPECT_TRUE(pending_actions().empty());
}

// Test that OnPendingDownloadsLoaded exits cleanly when no non-OTR coordinator
// is registered, including when only an OTR coordinator is present.
TEST_F(DownloadManagerServiceTest,
       OnPendingDownloadsLoadedWithoutRegularCoordinator) {
  service_->OnManagerGoingDown(&coordinator_);
  EXPECT_TRUE(coordinators().empty());

  Profile* otr_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  NiceMock<content::MockDownloadManager> otr_manager;
  download::SimpleDownloadManagerCoordinator otr_coordinator(
      base::NullCallback());
  otr_coordinator.SetSimpleDownloadManager(&otr_manager, false);
  UpdateCoordinatorForTest(&otr_coordinator, otr_profile->GetProfileKey());

  // OnPendingDownloadsLoaded() must skip OTR coordinators without querying
  // their downloads. Placed after UpdateCoordinatorForTest() because
  // AllDownloadEventNotifier queries GetAllDownloads() once on registration.
  EXPECT_CALL(otr_manager, GetAllDownloads(_)).Times(0);
  FinishInitialization(/*active_downloads_only=*/true);
  EXPECT_TRUE(is_pending_downloads_loaded());

  otr_coordinator.GetNotifier()->RemoveObserver(service_.get());
  coordinators().erase(otr_profile->GetProfileKey());
}

// Test that OTR download actions skip the pending queue and route directly to
// the OTR coordinator even before initialization completes.
TEST_F(DownloadManagerServiceTest,
       OffTheRecordActionsSkipQueueAndRouteToOtrCoordinator) {
  Profile* otr_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  NiceMock<content::MockDownloadManager> otr_manager;
  download::SimpleDownloadManagerCoordinator otr_coordinator(
      base::NullCallback());
  NiceMock<download::MockDownloadItem> otr_item;
  ON_CALL(otr_item, CanResume()).WillByDefault(Return(true));
  ON_CALL(otr_manager, GetDownloadByGuid("shared-guid"))
      .WillByDefault(Return(&otr_item));
  otr_coordinator.SetSimpleDownloadManager(&otr_manager, false);
  UpdateCoordinatorForTest(&otr_coordinator, otr_profile->GetProfileKey());
  absl::Cleanup detach_otr = [&] {
    otr_coordinator.GetNotifier()->RemoveObserver(service_.get());
    coordinators().erase(otr_profile->GetProfileKey());
  };

  download::MockDownloadItem* regular_item = AddDownloadItem("shared-guid");
  EXPECT_CALL(*regular_item, Resume(_)).Times(0);
  EXPECT_CALL(*regular_item, Pause()).Times(0);
  EXPECT_CALL(*regular_item, Cancel(_)).Times(0);
  EXPECT_CALL(*regular_item, Remove()).Times(0);

  EXPECT_CALL(otr_item, Resume(/*user_resume=*/true)).Times(1);
  EXPECT_CALL(otr_item, Pause()).Times(1);
  EXPECT_CALL(otr_item, Cancel(/*user_cancel=*/true)).Times(1);
  EXPECT_CALL(otr_item, Remove()).Times(1);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  ProfileKey* otr_key = otr_profile->GetProfileKey();

  service_->ResumeDownload(env, "shared-guid", otr_key);
  service_->PauseDownload(env, "shared-guid", otr_key);
  service_->CancelDownload(env, "shared-guid", otr_key);
  service_->RemoveDownload(env, "shared-guid", otr_key);
  EXPECT_TRUE(pending_actions().empty());
}

// Test that `OnProfileAdded()` registers coordinators for the regular profile
// and existing OTR profiles, and observes creation of subsequent OTR profiles.
TEST_F(DownloadManagerServiceTest,
       OnProfileAddedAndOffTheRecordProfileCreatedRegisterCoordinators) {
  SystemNetworkContextManager::CreateInstance(
      TestingBrowserProcess::GetGlobal()->local_state());
  absl::Cleanup delete_network_manager = [] {
    SystemNetworkContextManager::DeleteInstance();
  };

  JNIEnv* env = jni_zero::AttachCurrentThread();
  EXPECT_FALSE(DownloadManagerUtils::HasInProgressDownloadManagerForTesting(
      profile_.GetProfileKey()));
  service_->OnProfileAdded(env, &profile_);
  absl::Cleanup release_regular_ipdm = [&] {
    DownloadManagerUtils::RemoveInProgressDownloadManagerForTesting(
        profile_.GetProfileKey());
  };
  EXPECT_TRUE(DownloadManagerUtils::HasInProgressDownloadManagerForTesting(
      profile_.GetProfileKey()));
  EXPECT_THAT(coordinators(),
              Contains(Pair(profile_.GetProfileKey(),
                            SimpleDownloadManagerCoordinatorFactory::GetForKey(
                                profile_.GetProfileKey()))));

  // Creating an OTR profile after `OnProfileAdded()` triggers
  // `ProfileObserver`.
  Profile* otr_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  absl::Cleanup release_otr_ipdm = [&] {
    DownloadManagerUtils::RemoveInProgressDownloadManagerForTesting(
        otr_profile->GetProfileKey());
  };
  EXPECT_TRUE(DownloadManagerUtils::HasInProgressDownloadManagerForTesting(
      otr_profile->GetProfileKey()));
  EXPECT_THAT(coordinators(),
              Contains(Pair(otr_profile->GetProfileKey(),
                            SimpleDownloadManagerCoordinatorFactory::GetForKey(
                                otr_profile->GetProfileKey()))));

  // A second service receiving `OnProfileAdded()` when an OTR profile already
  // exists registers both immediately.
  auto second_service = std::make_unique<DownloadManagerService>();
  absl::Cleanup cleanup_second = [&] {
    DetachCoordinators(second_service.get());
    FlushUiTaskRunner();
  };
  second_service->OnProfileAdded(&profile_);
  EXPECT_TRUE(
      GetCoordinators(second_service.get()).contains(profile_.GetProfileKey()));
  EXPECT_TRUE(GetCoordinators(second_service.get())
                  .contains(otr_profile->GetProfileKey()));
  // Drain any `OnPendingDownloadsLoaded()` task posted with `Unretained(this)`
  // before tearing down `second_service` and `service_`.
  EXPECT_TRUE(base::test::RunUntil([&] {
    return is_pending_downloads_loaded() &&
           IsPendingDownloadsLoaded(second_service.get());
  }));
}

// Test that `UpdateCoordinator()` swaps observers cleanly and
// `OnManagerGoingDown()` removes only the matching coordinator.
TEST_F(DownloadManagerServiceTest,
       UpdateCoordinatorReplacesObserverAndOnManagerGoingDown) {
  NiceMock<content::MockDownloadManager> replacement_manager;
  download::SimpleDownloadManagerCoordinator replacement(base::NullCallback());
  replacement.SetSimpleDownloadManager(&replacement_manager,
                                       /*manages_all_history_downloads=*/true);
  absl::Cleanup detach_replacement = [&] {
    replacement.GetNotifier()->RemoveObserver(service_.get());
  };

  UpdateCoordinatorForTest(&replacement, profile_.GetProfileKey());
  EXPECT_THAT(coordinators(),
              Contains(Pair(profile_.GetProfileKey(), &replacement)));

  // Re-registering the same coordinator is a no-op.
  UpdateCoordinatorForTest(&replacement, profile_.GetProfileKey());
  EXPECT_THAT(coordinators(),
              Contains(Pair(profile_.GetProfileKey(), &replacement)));

  // Notifications from the old coordinator no longer reach `service_`, while
  // notifications from `replacement` do.
  static_cast<download::SimpleDownloadManager::Observer*>(&coordinator_)
      ->OnDownloadsInitialized();
  FlushUiTaskRunner();
  EXPECT_FALSE(is_manager_initialized());
  EXPECT_FALSE(is_pending_downloads_loaded());

  static_cast<download::SimpleDownloadManager::Observer*>(&replacement)
      ->OnDownloadsInitialized();
  FlushUiTaskRunner();
  EXPECT_TRUE(is_manager_initialized());
  EXPECT_TRUE(is_pending_downloads_loaded());

  // Going-down for an unregistered coordinator does not remove replacement.
  service_->OnManagerGoingDown(&coordinator_);
  EXPECT_THAT(coordinators(),
              Contains(Pair(profile_.GetProfileKey(), &replacement)));

  service_->OnManagerGoingDown(&replacement);
  EXPECT_FALSE(coordinators().contains(profile_.GetProfileKey()));
}

// Test that `Init()` in reduced mode registers the startup `ProfileKey`
// coordinator.
TEST_F(DownloadManagerServiceTest,
       InitReducedModeRegistersStartupProfileKeyCoordinator) {
  SystemNetworkContextManager::CreateInstance(
      TestingBrowserProcess::GetGlobal()->local_state());
  absl::Cleanup delete_network_manager = [] {
    SystemNetworkContextManager::DeleteInstance();
  };
  ProfileKeyStartupAccessor::GetInstance()->SetProfileKey(
      profile_.GetProfileKey());
  absl::Cleanup reset_accessor = [&] {
    DownloadManagerUtils::RemoveInProgressDownloadManagerForTesting(
        profile_.GetProfileKey());
    ProfileKeyStartupAccessor::GetInstance()->Reset();
  };

  JNIEnv* env = jni_zero::AttachCurrentThread();
  EXPECT_FALSE(DownloadManagerUtils::HasInProgressDownloadManagerForTesting(
      profile_.GetProfileKey()));
  service_->Init(env, /*obj=*/nullptr, /*is_profile_added=*/false);
  EXPECT_TRUE(DownloadManagerUtils::HasInProgressDownloadManagerForTesting(
      profile_.GetProfileKey()));
  EXPECT_THAT(coordinators(),
              Contains(Pair(profile_.GetProfileKey(),
                            SimpleDownloadManagerCoordinatorFactory::GetForKey(
                                profile_.GetProfileKey()))));
  // Detach observers so no further `OnDownloadsInitialized()` notifications can
  // post tasks referencing `service_`, then flush any already-queued UI tasks.
  DetachCoordinators(service_.get());
  FlushUiTaskRunner();
}

// Test that `RenameDownload()` forwards rename results to the Java callback for
// both existing and missing items.
TEST_F(DownloadManagerServiceTest,
       RenameDownloadInvokesJavaCallbackForItemAndMissingItem) {
  download::MockDownloadItem* item = AddDownloadItem("rename-guid");
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ProfileKey* profile_key = profile_.GetProfileKey();

  int rename_result = -1;
  jni_zero::ScopedJavaLocalRef<JJniOnceCallback<JInteger>> j_success_cb =
      base::android::ToJniCallback<JInteger>(base::BindOnce(
          [](int* out, int result) { *out = result; }, &rename_result));
  EXPECT_CALL(*item, Rename(base::FilePath("renamed.pdf"), _))
      .WillOnce([](const base::FilePath&,
                   download::DownloadItem::RenameDownloadCallback cb) {
        std::move(cb).Run(
            download::DownloadItem::DownloadRenameResult::SUCCESS);
      });

  service_->RenameDownload(env, "rename-guid", "renamed.pdf", j_success_cb,
                           profile_key);
  EXPECT_EQ(rename_result,
            static_cast<int>(
                OfflineItemUtils::ConvertDownloadRenameResultToRenameResult(
                    download::DownloadItem::DownloadRenameResult::SUCCESS)));

  int missing_result = -1;
  base::RunLoop missing_loop;
  jni_zero::ScopedJavaLocalRef<JJniOnceCallback<JInteger>> j_missing_cb =
      base::android::ToJniCallback<JInteger>(base::BindOnce(
          [](int* out, base::OnceClosure quit, int result) {
            *out = result;
            std::move(quit).Run();
          },
          &missing_result, missing_loop.QuitClosure()));
  service_->RenameDownload(env, "missing-guid", "renamed.pdf", j_missing_cb,
                           profile_key);
  missing_loop.Run();
  EXPECT_EQ(
      missing_result,
      static_cast<
          int>(OfflineItemUtils::ConvertDownloadRenameResultToRenameResult(
          download::DownloadItem::DownloadRenameResult::FAILURE_UNAVAILABLE)));
}

// Test that `UpdateLastAccessTime()` updates existing items and ignores missing
// GUIDs.
TEST_F(DownloadManagerServiceTest,
       UpdateLastAccessTimeUpdatesExistingItemAndIgnoresMissing) {
  download::MockDownloadItem* item = AddDownloadItem("access-guid");
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ProfileKey* profile_key = profile_.GetProfileKey();

  EXPECT_CALL(*item, SetLastAccessTime(Ne(base::Time()))).Times(1);
  service_->UpdateLastAccessTime(env, "access-guid", profile_key);
  service_->UpdateLastAccessTime(env, "missing-guid", profile_key);
}

// Test `OpenDownload()` and `OpenDownloadsPage()` early-return guards when
// uninitialized, missing an item, or without a Java peer.
TEST_F(DownloadManagerServiceTest, OpenDownloadAndOpenDownloadsPageGuards) {
  AddDownloadItem("open-guid");
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ProfileKey* profile_key = profile_.GetProfileKey();

  // Uninitialized manager returns before querying `GetDownloadByGuid()`.
  EXPECT_CALL(manager_, GetDownloadByGuid(_)).Times(0);
  service_->OpenDownload(env, "open-guid", profile_key,
                         static_cast<int32_t>(DownloadOpenSource::kUnknown));
  testing::Mock::VerifyAndClearExpectations(&manager_);

  FinishInitialization(/*active_downloads_only=*/false);
  // Missing item and valid item with null `java_ref_` both query
  // `GetDownloadByGuid()` and return safely.
  EXPECT_CALL(manager_, GetDownloadByGuid("missing-guid")).Times(1);
  EXPECT_CALL(manager_, GetDownloadByGuid("open-guid")).Times(1);
  service_->OpenDownload(env, "missing-guid", profile_key,
                         static_cast<int32_t>(DownloadOpenSource::kUnknown));
  service_->OpenDownload(env, "open-guid", profile_key,
                         static_cast<int32_t>(DownloadOpenSource::kUnknown));
  service_->OpenDownloadsPage(nullptr, DownloadOpenSource::kUnknown);
  service_->OpenDownloadsPage(&profile_, DownloadOpenSource::kUnknown);
}

// Test that `GetAllDownloads()` queues requests before full initialization,
// drains them on full initialization, and resolves both normal and reduced-mode
// keys.
TEST_F(DownloadManagerServiceTest,
       GetAllDownloadsQueuesBeforeInitAndDrainsOnFullInit) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* managed_profile =
      profile_manager.CreateTestingProfile(chrome::kInitialProfile);
  ProfileKey* profile_key = managed_profile->GetProfileKey();

  JNIEnv* env = jni_zero::AttachCurrentThread();

  service_->GetAllDownloads(env, profile_key);
  EXPECT_THAT(pending_get_downloads_profiles(), Contains(profile_key));

  service_->OnDownloadsInitialized(&coordinator_,
                                   /*active_downloads_only=*/false);
  EXPECT_TRUE(pending_get_downloads_profiles().empty());
  EXPECT_TRUE(
      base::test::RunUntil([&] { return is_pending_downloads_loaded(); }));

  // Subsequent GetAllDownloads calls execute immediately without re-queuing.
  service_->GetAllDownloads(env, profile_key);
  EXPECT_TRUE(pending_get_downloads_profiles().empty());

  // Reduced-mode ProfileKey resolves through
  // ProfileManager::GetActiveUserProfile.
  ProfileKeyStartupAccessor::GetInstance()->SetProfileKey(profile_key);
  absl::Cleanup reset_accessor = [] {
    ProfileKeyStartupAccessor::GetInstance()->Reset();
  };
  EXPECT_EQ(GetDownloadManagerForTest(profile_key),
            managed_profile->GetDownloadManager());
}

// Test observer and static cancellation guards for transient items and null
// `java_ref_`, plus singleton lookup.
TEST_F(DownloadManagerServiceTest,
       ObserverCallbacksAndCanceledGuardTransientAndNullJavaRef) {
  download::MockDownloadItem* transient_item = AddDownloadItem("transient");
  ON_CALL(*transient_item, IsTransient()).WillByDefault(Return(true));
  download::MockDownloadItem* normal_item = AddDownloadItem("normal");
  ON_CALL(*normal_item, IsTransient()).WillByDefault(Return(false));

  EXPECT_CALL(*transient_item, GetGuid()).Times(0);
  EXPECT_CALL(*normal_item, GetGuid()).Times(0);

  service_->OnDownloadCreated(&coordinator_, transient_item);
  service_->OnDownloadUpdated(&coordinator_, normal_item);
  service_->OnDownloadRemoved(&coordinator_, transient_item);
  service_->OnDownloadRemoved(&coordinator_, normal_item);
  DownloadManagerService::OnDownloadCanceled(transient_item,
                                             /*has_no_external_storage=*/true);
  EXPECT_NE(DownloadManagerService::GetInstance(), nullptr);
}

// Test `CreateJavaDownloadInfo()` for both regular items (known remaining time,
// standard URL) and OTR items (unknown remaining time, `data:` URL stripping).
TEST_F(DownloadManagerServiceTest,
       CreateJavaDownloadInfoRegularAndOffTheRecord) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  GURL regular_url("https://example.com/report.pdf");
  GURL referrer_url("https://example.com/");

  download::MockDownloadItem* regular_item = AddDownloadItem("info-regular");
  ON_CALL(*regular_item, TimeRemaining(_))
      .WillByDefault([](base::TimeDelta* remaining) {
        *remaining = base::Seconds(5);
        return true;
      });
  ON_CALL(*regular_item, GetOriginalUrl())
      .WillByDefault(ReturnRefOfCopy(regular_url));
  ON_CALL(*regular_item, GetURL()).WillByDefault(ReturnRefOfCopy(regular_url));
  ON_CALL(*regular_item, GetReferrerUrl())
      .WillByDefault(ReturnRefOfCopy(referrer_url));
  ON_CALL(*regular_item, GetFileNameToReportUser())
      .WillByDefault(Return(base::FilePath("report.pdf")));
  ON_CALL(*regular_item, GetTargetFilePath())
      .WillByDefault(ReturnRefOfCopy(base::FilePath("/tmp/report.pdf")));
  ON_CALL(*regular_item, GetMimeType())
      .WillByDefault(Return("application/pdf"));
  content::DownloadItemUtils::AttachInfoForTesting(regular_item, &profile_,
                                                   nullptr);

  jni_zero::ScopedJavaLocalRef<jobject> j_regular_info =
      DownloadManagerService::CreateJavaDownloadInfo(env, regular_item);
  ASSERT_FALSE(j_regular_info.is_null());
  EXPECT_EQ(url::GURLAndroid::ToNativeGURL(
                env, Java_DownloadInfo_getOriginalUrl(env, j_regular_info)),
            regular_url);
  EXPECT_EQ(Java_DownloadInfo_getTimeRemainingInMillis(env, j_regular_info),
            5000);
  EXPECT_FALSE(Java_DownloadInfo_isOffTheRecord(env, j_regular_info));
  EXPECT_TRUE(Java_DownloadInfo_getOtrProfileId(env, j_regular_info).is_null());

  Profile* otr_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  GURL data_url("data:text/plain;base64,SGVsbG8=");
  download::MockDownloadItem* otr_item = AddDownloadItem("info-otr");
  ON_CALL(*otr_item, TimeRemaining(_)).WillByDefault(Return(false));
  ON_CALL(*otr_item, GetOriginalUrl()).WillByDefault(ReturnRefOfCopy(data_url));
  ON_CALL(*otr_item, GetURL()).WillByDefault(ReturnRefOfCopy(data_url));
  ON_CALL(*otr_item, GetReferrerUrl())
      .WillByDefault(ReturnRefOfCopy(referrer_url));
  ON_CALL(*otr_item, GetFileNameToReportUser())
      .WillByDefault(Return(base::FilePath("hello.txt")));
  ON_CALL(*otr_item, GetTargetFilePath())
      .WillByDefault(ReturnRefOfCopy(base::FilePath("/tmp/hello.txt")));
  ON_CALL(*otr_item, GetMimeType()).WillByDefault(Return("text/plain"));
  content::DownloadItemUtils::AttachInfoForTesting(otr_item, otr_profile,
                                                   nullptr);

  jni_zero::ScopedJavaLocalRef<jobject> j_otr_info =
      DownloadManagerService::CreateJavaDownloadInfo(env, otr_item);
  ASSERT_FALSE(j_otr_info.is_null());
  EXPECT_TRUE(url::GURLAndroid::ToNativeGURL(
                  env, Java_DownloadInfo_getOriginalUrl(env, j_otr_info))
                  .is_empty());
  EXPECT_EQ(Java_DownloadInfo_getTimeRemainingInMillis(env, j_otr_info), -1);
  EXPECT_TRUE(Java_DownloadInfo_isOffTheRecord(env, j_otr_info));
  EXPECT_FALSE(Java_DownloadInfo_getOtrProfileId(env, j_otr_info).is_null());
}
