// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_service.h"

#import <utility>
#import <vector>

#import "base/base64.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/task_traits.h"
#import "base/task/thread_pool.h"
#import "base/threading/scoped_blocking_call.h"
#import "base/time/time.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "crypto/hash.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_histograms.h"
#import "ios/chrome/browser/download/model/auto_deletion/scheduled_file.h"
#import "ios/chrome/browser/download/model/download_directory_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/web/public/download/download_task.h"

namespace {

// Returns a `base::FilePath` object pointing to the location on the device
// where `file` persists, or an empty `base::FilePath` if the filename is
// invalid.
base::FilePath GetFilePathForScheduledFile(
    const base::FilePath& downloads_dir,
    const auto_deletion::ScheduledFile& file) {
  base::FilePath filename = file.filepath().BaseName();
  if (downloads_dir.empty() || filename.empty() || filename.IsAbsolute() ||
      filename.ReferencesParent() ||
      filename.value() == base::FilePath::kCurrentDirectory) {
    return base::FilePath();
  }
  return downloads_dir.Append(filename);
}

std::optional<base::File::Info> GetFileInfo(base::FilePath path) {
  base::File::Info info;
  if (!base::GetFileInfo(path, &info)) {
    return std::nullopt;
  }

  return info;
}

// Removes `files_to_delete` from the device and returns the entries that
// should be removed from the schedule (deleted, missing, or user-modified).
// Entries that fail due to transient read or removal errors are omitted so they
// can be retried later. It is intended to be invoked on a background thread.
std::vector<auto_deletion::ScheduledFile> RemoveScheduledFilesHelper(
    const base::FilePath& downloads_dir,
    const std::vector<auto_deletion::ScheduledFile>& files_to_delete) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  std::vector<auto_deletion::ScheduledFile> files_to_unschedule;
  if (downloads_dir.empty()) {
    return files_to_unschedule;
  }

  // Delete the files from the file system.
  for (const auto& file : files_to_delete) {
    base::UmaHistogramEnumeration(
        kAutoDeletionServiceActionsHistogram,
        AutoDeletionServiceActions::kScheduledFileIdentifiedForRemoval);
    base::FilePath file_path = GetFilePathForScheduledFile(downloads_dir, file);

    if (file_path.empty() || !base::PathExists(file_path)) {
      base::UmaHistogramEnumeration(
          kAutoDeletionServiceFileRemovalFailureHistogram,
          AutoDeletionServiceFileRemovalFailures::kFileDoesNotExist);
      files_to_unschedule.push_back(file);
      continue;
    }

    std::optional<base::File::Info> info = GetFileInfo(file_path);
    if (!info.has_value()) {
      base::UmaHistogramEnumeration(
          kAutoDeletionServiceFileRemovalFailureHistogram,
          AutoDeletionServiceFileRemovalFailures::kFileReadFailure);
      continue;
    }

    if (file.download_time() != info->last_modified) {
      base::UmaHistogramEnumeration(
          kAutoDeletionServiceFileRemovalFailureHistogram,
          AutoDeletionServiceFileRemovalFailures::
              kLastModifiedTimestampMismatch);
      files_to_unschedule.push_back(file);
      continue;
    }

    if (!base::DeleteFile(file_path)) {
      base::UmaHistogramEnumeration(
          kAutoDeletionServiceFileRemovalFailureHistogram,
          AutoDeletionServiceFileRemovalFailures::kGenericRemovalError);
      continue;
    }

    base::UmaHistogramEnumeration(
        kAutoDeletionServiceActionsHistogram,
        AutoDeletionServiceActions::kScheduledFileRemovedFromDevice);
    files_to_unschedule.push_back(file);
  }

  return files_to_unschedule;
}

}  // namespace

namespace auto_deletion {

AutoDeletionService::AutoDeletionService(PrefService* local_state)
    : scheduler_(local_state) {}

AutoDeletionService::~AutoDeletionService() = default;

// static
void AutoDeletionService::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(prefs::kDownloadAutoDeletionEnabled, false);
  registry->RegisterBooleanPref(prefs::kDownloadAutoDeletionIPHShown, false);
  registry->RegisterListPref(prefs::kDownloadAutoDeletionScheduledFiles);
}

void AutoDeletionService::SetDownloadTask(web::DownloadTask* task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Ignore if there is already a download task being processed.
  if (download_task_) {
    return;
  }

  CHECK(task);
  switch (task->GetState()) {
    case web::DownloadTask::State::kCancelled:
    case web::DownloadTask::State::kFailedNotResumable:
    // Ignore already-complete tasks whose final file path callback may have
    // already run, so the single active slot cannot be wedged waiting for
    // SetDownloadPath().
    case web::DownloadTask::State::kComplete:
      return;
    case web::DownloadTask::State::kNotStarted:
    case web::DownloadTask::State::kInProgress:
    case web::DownloadTask::State::kFailed:
      break;
  }

  download_task_ = task;
  download_task_details_ = {};
  download_task_observation_.Observe(download_task_);
}

bool AutoDeletionService::IsTrackingTask(const web::DownloadTask* task) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return task && task == download_task_;
}

void AutoDeletionService::SetEnrollmentStatus(const web::DownloadTask* task,
                                              DeletionEnrollmentStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsTrackingTask(task)) {
    return;
  }

  download_task_details_.enrollment_status = status;
  if (status == DeletionEnrollmentStatus::kNotEnrolled) {
    ClearActiveTask();
    return;
  }
  MaybeScheduleFileForDeletion();
}

void AutoDeletionService::SetDownloadPath(const web::DownloadTask* task,
                                          const base::FilePath& path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsTrackingTask(task)) {
    return;
  }

  download_task_details_.path = path;
  MaybeScheduleFileForDeletion();
}

void AutoDeletionService::RemoveScheduledFilesReadyForDeletion(
    base::OnceClosure closure) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Identify all of the files that are ready for deletion.
  const base::Time now = base::Time::Now();
  std::vector<ScheduledFile> files_to_delete =
      scheduler_.IdentifyExpiredFiles(now);
  base::FilePath downloads_dir;
  GetDownloadsDirectory(&downloads_dir);

  // Perform file deletion on a background sequence to avoid blocking the main
  // sequence with disk I/O.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {
          base::MayBlock(),
          base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN,
          base::ThreadPolicy::PREFER_BACKGROUND,
      },
      base::BindOnce(&RemoveScheduledFilesHelper, downloads_dir,
                     std::move(files_to_delete)),
      base::BindOnce(&AutoDeletionService::OnFilesDeletedFromDisk,
                     weak_ptr_factory_.GetWeakPtr(), std::move(closure)));
}

void AutoDeletionService::Clear() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  scheduler_.Clear();
}

void AutoDeletionService::ClearActiveTask() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  download_task_observation_.Reset();
  download_task_ = nullptr;
  download_task_details_ = {};
}

void AutoDeletionService::MaybeScheduleFileForDeletion() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!AreAllPreconditionsMet()) {
    return;
  }

  base::FilePath path = download_task_details_.path;
  ClearActiveTask();

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {
          base::MayBlock(),
          base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN,
          base::ThreadPolicy::PREFER_BACKGROUND,
      },
      base::BindOnce(&GetFileInfo, path),
      base::BindOnce(&AutoDeletionService::ScheduleFileForDeletion,
                     weak_ptr_factory_.GetWeakPtr(), path));
}

void AutoDeletionService::ScheduleFileForDeletion(
    base::FilePath path,
    std::optional<base::File::Info> info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!info.has_value()) {
    return;
  }

  ScheduledFile file(path, info->last_modified);
  scheduler_.ScheduleFile(file);
  base::UmaHistogramEnumeration(
      kAutoDeletionServiceActionsHistogram,
      AutoDeletionServiceActions::kFileScheduledForAutoDeletion);
}

void AutoDeletionService::OnFilesDeletedFromDisk(
    base::OnceClosure closure,
    const std::vector<ScheduledFile>& files_to_remove) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  scheduler_.RemoveExpiredFiles(files_to_remove);
  std::move(closure).Run();
}

bool AutoDeletionService::AreAllPreconditionsMet() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!download_task_) {
    return false;
  }

  return download_task_details_.enrollment_status ==
             DeletionEnrollmentStatus::kEnrolled &&
         download_task_details_.download_complete &&
         !download_task_details_.path.empty();
}

void AutoDeletionService::OnDownloadUpdated(web::DownloadTask* download_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(download_task, download_task_);

  switch (download_task->GetState()) {
    case web::DownloadTask::State::kNotStarted:
    case web::DownloadTask::State::kInProgress:
    case web::DownloadTask::State::kFailed:
      return;
    case web::DownloadTask::State::kComplete:
      download_task_details_.download_complete = true;
      MaybeScheduleFileForDeletion();
      return;
    case web::DownloadTask::State::kCancelled:
    case web::DownloadTask::State::kFailedNotResumable:
      ClearActiveTask();
      return;
  }
}

void AutoDeletionService::OnDownloadDestroyed(
    web::DownloadTask* download_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(download_task, download_task_);
  ClearActiveTask();
}

}  // namespace auto_deletion
