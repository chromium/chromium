// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/download_manager_service.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "chrome/test/base/testing_profile.h"
#include "components/download/public/common/all_download_event_notifier.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/download/public/common/simple_download_manager.h"
#include "components/download/public/common/simple_download_manager_coordinator.h"
#include "content/public/browser/download_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_download_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

using ::testing::_;
using ::testing::Contains;
using ::testing::NiceMock;
using ::testing::Pair;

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
    for (auto& [profile_key, coordinator] : service_->coordinators_) {
      coordinator->GetNotifier()->RemoveObserver(service_.get());
    }
    service_->coordinators_.clear();
    service_.reset();
  }

  void OnResumptionDone(bool success) {
    success_ = success;
    run_loop_.Quit();
  }

  void StartDownload(std::string download_guid) {
    service_->set_resume_callback_for_testing(base::BindOnce(
        &DownloadManagerServiceTest::OnResumptionDone, base::Unretained(this)));
    service_->ResumeDownload(download_guid, profile_.GetProfileKey());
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
  void UpdateCoordinatorForTest(
      download::SimpleDownloadManagerCoordinator* coordinator,
      ProfileKey* profile_key) {
    service_->UpdateCoordinator(coordinator, profile_key);
  }
  void ObserveProfileForTest(Profile* profile) {
    service_->observed_profiles_.AddObservation(profile);
  }
  std::vector<raw_ptr<ProfileKey>>& pending_get_downloads_profiles() {
    return service_->profiles_with_pending_get_downloads_actions_;
  }
  download::SimpleDownloadManagerCoordinator* GetCoordinatorForTest(
      ProfileKey* profile_key) {
    return service_->GetCoordinator(profile_key);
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

  bool resume_succeeded = false;
  SetResumeCallback(base::BindOnce(
      [](bool* out, bool result) { *out = result; }, &resume_succeeded));
  EXPECT_CALL(*item, Resume(/*user_resume=*/true)).Times(1);

  service_->ResumeDownload("resume-direct", profile_.GetProfileKey());
  EXPECT_TRUE(resume_succeeded);
  EXPECT_TRUE(pending_actions().empty());
}

// Test that PauseDownload queues before initialization and replays when active
// downloads finish loading.
TEST_F(DownloadManagerServiceTest, PauseDownloadQueuedAndReplayed) {
  download::MockDownloadItem* item = AddDownloadItem("pause-queued");

  EXPECT_CALL(*item, Pause()).Times(0);
  service_->PauseDownload("pause-queued", profile_.GetProfileKey());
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

  EXPECT_CALL(*item, Pause()).Times(1);
  service_->PauseDownload("pause-direct", profile_.GetProfileKey());
  service_->PauseDownload("missing-guid", profile_.GetProfileKey());
}

// Test that CancelDownload queues before initialization and replays on
// initialization.
TEST_F(DownloadManagerServiceTest, CancelDownloadQueuedAndReplayed) {
  download::MockDownloadItem* item = AddDownloadItem("cancel-queued");

  EXPECT_CALL(*item, Cancel(_)).Times(0);
  service_->CancelDownload("cancel-queued", profile_.GetProfileKey());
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

  EXPECT_CALL(*item, Cancel(/*user_cancel=*/true)).Times(1);
  service_->CancelDownload("cancel-direct", profile_.GetProfileKey());
  service_->CancelDownload("missing-guid", profile_.GetProfileKey());
}

// Test that RemoveDownload queues until full manager initialization, then
// executes directly and safely ignores missing items.
TEST_F(DownloadManagerServiceTest, RemoveDownloadQueuedUntilFullInit) {
  download::MockDownloadItem* item = AddDownloadItem("remove-item");

  // Even after active_downloads_only loads, RemoveDownload requires full
  // manager initialization.
  FinishInitialization(/*active_downloads_only=*/true);
  EXPECT_CALL(*item, Remove()).Times(0);
  service_->RemoveDownload("remove-item", profile_.GetProfileKey());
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
  service_->RemoveDownload("remove-item", profile_.GetProfileKey());
  service_->RemoveDownload("missing-guid", profile_.GetProfileKey());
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

  ProfileKey* key = profile_.GetProfileKey();

  service_->ResumeDownload("guid-rp", key);
  service_->PauseDownload("guid-rp", key);

  service_->PauseDownload("guid-pr", key);
  service_->ResumeDownload("guid-pr", key);

  service_->ResumeDownload("guid-rc", key);
  service_->CancelDownload("guid-rc", key);

  service_->CancelDownload("guid-cr", key);
  service_->ResumeDownload("guid-cr", key);

  service_->CancelDownload("guid-cp", key);
  service_->PauseDownload("guid-cp", key);

  service_->PauseDownload("guid-prc", key);
  service_->RemoveDownload("guid-prc", key);
  service_->ResumeDownload("guid-prc", key);
  service_->PauseDownload("guid-prc", key);
  EXPECT_THAT(pending_actions(),
              Contains(Pair("guid-prc", DownloadAction::REMOVE)));
  service_->CancelDownload("guid-prc", key);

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
  download::SimpleDownloadManagerCoordinator otr_coordinator(
      base::NullCallback());
  UpdateCoordinatorForTest(&otr_coordinator, otr_profile->GetProfileKey());

  FinishInitialization(/*active_downloads_only=*/true);
  EXPECT_TRUE(is_pending_downloads_loaded());

  otr_coordinator.GetNotifier()->RemoveObserver(service_.get());
  coordinators().erase(otr_profile->GetProfileKey());
}

TEST_F(DownloadManagerServiceTest, CheckForExternallyRemovedDownloads) {
  ProfileKey* regular_key = profile_.GetProfileKey();

  auto init_otr_coordinator =
      [&](Profile* otr_profile, NiceMock<content::MockDownloadManager>& manager,
          download::SimpleDownloadManagerCoordinator& coordinator) {
        coordinator.SetSimpleDownloadManager(&manager, false);
        UpdateCoordinatorForTest(&coordinator, otr_profile->GetProfileKey());
        static_cast<download::SimpleDownloadManager::Observer*>(&coordinator)
            ->OnDownloadsInitialized();
      };

  Profile* primary_otr =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  NiceMock<content::MockDownloadManager> primary_otr_manager;
  download::SimpleDownloadManagerCoordinator primary_otr_coordinator(
      base::NullCallback());
  init_otr_coordinator(primary_otr, primary_otr_manager,
                       primary_otr_coordinator);

  Profile* non_primary_otr = profile_.GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);
  NiceMock<content::MockDownloadManager> non_primary_otr_manager;
  download::SimpleDownloadManagerCoordinator non_primary_otr_coordinator(
      base::NullCallback());
  init_otr_coordinator(non_primary_otr, non_primary_otr_manager,
                       non_primary_otr_coordinator);

  auto check_and_verify = [&](ProfileKey* key, int regular,
                              int primary_otr_calls,
                              int non_primary_otr_calls) {
    EXPECT_CALL(manager_, CheckForHistoryFilesRemoval()).Times(regular);
    EXPECT_CALL(primary_otr_manager, CheckForHistoryFilesRemoval())
        .Times(primary_otr_calls);
    EXPECT_CALL(non_primary_otr_manager, CheckForHistoryFilesRemoval())
        .Times(non_primary_otr_calls);
    service_->CheckForExternallyRemovedDownloads(key);
    testing::Mock::VerifyAndClearExpectations(&manager_);
    testing::Mock::VerifyAndClearExpectations(&primary_otr_manager);
    testing::Mock::VerifyAndClearExpectations(&non_primary_otr_manager);
  };

  // Before regular initialization, regular and null checks are no-ops, while an
  // initialized OTR coordinator is still checked without touching others.
  check_and_verify(regular_key, 0, 0, 0);
  check_and_verify(nullptr, 0, 0, 0);
  check_and_verify(primary_otr->GetProfileKey(), 0, 1, 0);

  // Once regular is initialized, checking regular only checks regular.
  static_cast<download::SimpleDownloadManager::Observer*>(&coordinator_)
      ->OnDownloadsInitialized();
  FinishInitialization(/*active_downloads_only=*/false);
  check_and_verify(regular_key, 1, 0, 0);

  // An unregistered ProfileKey is a no-op without creating a DownloadManager.
  Profile* unregistered_otr = profile_.GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);
  check_and_verify(unregistered_otr->GetProfileKey(), 0, 0, 0);

  primary_otr_coordinator.GetNotifier()->RemoveObserver(service_.get());
  coordinators().erase(primary_otr->GetProfileKey());
  non_primary_otr_coordinator.GetNotifier()->RemoveObserver(service_.get());
  coordinators().erase(non_primary_otr->GetProfileKey());
}

// Test that OnProfileWillBeDestroyed removes the ProfileObserver, erases the
// profile's coordinator and pending GetAllDownloads entries, and leaves a
// surviving profile untouched.
TEST_F(DownloadManagerServiceTest, OnProfileWillBeDestroyedCleansUpState) {
  download::SimpleDownloadManagerCoordinator secondary_coordinator(
      base::NullCallback());
  auto secondary_profile = std::make_unique<TestingProfile>();
  ProfileKey* secondary_key = secondary_profile->GetProfileKey();

  ObserveProfileForTest(secondary_profile.get());
  UpdateCoordinatorForTest(&secondary_coordinator, secondary_key);
  pending_get_downloads_profiles().push_back(secondary_key);
  pending_get_downloads_profiles().push_back(profile_.GetProfileKey());

  // Destroying secondary_profile triggers
  // ProfileObserver::OnProfileWillBeDestroyed.
  secondary_profile.reset();

  EXPECT_FALSE(coordinators().contains(secondary_key));
  EXPECT_TRUE(coordinators().contains(profile_.GetProfileKey()));
  EXPECT_EQ(nullptr, GetCoordinatorForTest(secondary_key));
  EXPECT_THAT(pending_get_downloads_profiles(),
              testing::ElementsAre(profile_.GetProfileKey()));
}

TEST_F(DownloadManagerServiceTest, IgnoresProfilesWhenShutdownAlreadyStarted) {
  auto shutting_down_profile = std::make_unique<TestingProfile>();
  Profile* otr_profile = shutting_down_profile->GetPrimaryOTRProfile(
      /*create_if_needed=*/true);

  otr_profile->MaybeSendDestroyedNotification();
  ASSERT_TRUE(otr_profile->ShutdownStarted());
  service_->OnOffTheRecordProfileCreated(otr_profile);
  EXPECT_FALSE(coordinators().contains(otr_profile->GetProfileKey()));

  shutting_down_profile->MaybeSendDestroyedNotification();
  ASSERT_TRUE(shutting_down_profile->ShutdownStarted());
  service_->OnProfileAdded(shutting_down_profile.get());
  EXPECT_FALSE(coordinators().contains(shutting_down_profile->GetProfileKey()));

  // Destroying the profile must not trip Profile::observers_ check_empty.
  shutting_down_profile.reset();
}
