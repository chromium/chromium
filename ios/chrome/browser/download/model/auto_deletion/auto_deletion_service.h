// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_AUTO_DELETION_AUTO_DELETION_SERVICE_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_AUTO_DELETION_AUTO_DELETION_SERVICE_H_

#import <Foundation/Foundation.h>

#import <vector>

#import "base/files/file.h"
#import "base/files/file_path.h"
#import "base/functional/callback_forward.h"
#import "base/memory/raw_ref.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "ios/chrome/browser/download/model/auto_deletion/scheduler.h"
#import "ios/web/public/download/download_task_observer.h"

class PrefRegistrySimple;
class PrefService;
namespace web {
class DownloadTask;
}  // namespace web

namespace auto_deletion {
class ScheduledFile;

// An enum value that stores whether the user's decision on enroll the file
// in Auto-deletion has been made.
enum class DeletionEnrollmentStatus {
  kUndecided,
  kEnrolled,
  kNotEnrolled,
};

// This struct contains the details that the Auto-deletion system needs to
// complete scheduling the file for Auto-deletion.
struct DownloadTaskDetails {
  // The DeletionEnrollmentStatus associated with the web::DownloadTask.
  DeletionEnrollmentStatus enrollment_status =
      DeletionEnrollmentStatus::kUndecided;
  // The filepath at which the downloaded content is located.
  base::FilePath path;
  // A boolean indicating that the DownloadTask finished.
  bool download_complete = false;
};

// Service responsible for the orchestration of the various functionality within
// the auto-deletion system.
class AutoDeletionService : public web::DownloadTaskObserver {
 public:
  explicit AutoDeletionService(PrefService* local_state);
  ~AutoDeletionService() override;

  // Registers the auto deletion Chrome settings status.
  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

  // Sets the download task that the AutoDeletionService should process. The
  // download task is expected to be set once per download and before the other
  // setter functions are called. If another task is already being tracked, or
  // if `task` is already cancelled or non-resumably failed, `task` is ignored.
  // If `task` is already complete and its file has already been moved, callers
  // must also call SetDownloadPath() with the confirmed post-move path.
  void SetDownloadTask(web::DownloadTask* task);

  // Returns whether `task` is the download task currently being tracked by this
  // service.
  bool IsTrackingTask(const web::DownloadTask* task) const;

  // Sets the enrollment status of `task`. Ignored if `task` is not the
  // currently tracked download task.
  void SetEnrollmentStatus(const web::DownloadTask* task,
                           DeletionEnrollmentStatus status);

  // Sets the file path where `task`'s downloaded content is permanently
  // located. Ignored if `task` is not the currently tracked download task.
  void SetDownloadPath(const web::DownloadTask* task,
                       const base::FilePath& path);

  // Deletes the files that have been marked as ready for deletion.
  void RemoveScheduledFilesReadyForDeletion(base::OnceClosure closure);

  // Untracks all the files that were scheduled for auto-deletion.
  void Clear();

 private:
  base::ScopedObservation<web::DownloadTask, web::DownloadTaskObserver>
      download_task_observation_{this};

  // Clears the currently tracked download task and its details without
  // invalidating unrelated in-flight async callbacks.
  void ClearActiveTask();

  // Schedules the download task for auto-deletion if all preconditions are met.
  void MaybeScheduleFileForDeletion();

  // Schedules `path` for auto-deletion using its file metadata `info`.
  void ScheduleFileForDeletion(base::FilePath path,
                               std::optional<base::File::Info> info);

  // Notifies `Scheduler` to remove the processed `ScheduledFile` entries.
  void OnFilesDeletedFromDisk(
      base::OnceClosure closure,
      const std::vector<ScheduledFile>& files_to_remove);

  // Checks whether all the preconditions necessary to schedule a file for
  // Auto-deletion are set.
  bool AreAllPreconditionsMet() const;

  // web::DownloadTaskObserver:
  void OnDownloadUpdated(web::DownloadTask* download_task) override;
  void OnDownloadDestroyed(web::DownloadTask* download_task) override;

  SEQUENCE_CHECKER(sequence_checker_);

  // The Scheduler object which tracks and manages the downloaded files
  // scheduled for automatic deletion.
  Scheduler scheduler_;

  // The download task that the AutoDeletionService is currently processing.
  raw_ptr<web::DownloadTask> download_task_ = nullptr;

  // The details associated with the download task that the AutoDeletionService
  // is currently processing.
  DownloadTaskDetails download_task_details_;

  // Weak factory.
  base::WeakPtrFactory<AutoDeletionService> weak_ptr_factory_{this};
};

}  // namespace auto_deletion

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_AUTO_DELETION_AUTO_DELETION_SERVICE_H_
