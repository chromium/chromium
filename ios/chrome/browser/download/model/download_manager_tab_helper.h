// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_MANAGER_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_MANAGER_TAB_HELPER_H_

#import <memory>

#import "base/files/file_path.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/download/model/download_manager_tab_helper_delegate.h"
#import "ios/web/public/download/download_task_observer.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"

@protocol SnackbarCommands;

class DownloadFileService;

namespace enterprise_connectors {
struct FileDownloadScanningResources;
}

namespace web {
class DownloadTask;
class NavigationContext;
class WebState;
}  // namespace web

// TabHelper which manages a single file download.
class DownloadManagerTabHelper
    : public web::WebStateUserData<DownloadManagerTabHelper>,
      public web::WebStateObserver,
      public web::DownloadTaskObserver {
 public:
  DownloadManagerTabHelper(const DownloadManagerTabHelper&) = delete;
  DownloadManagerTabHelper& operator=(const DownloadManagerTabHelper&) = delete;

  ~DownloadManagerTabHelper() override;

  // Set the current download task for this tab.
  virtual void SetCurrentDownload(std::unique_ptr<web::DownloadTask> task);

  // Returns the confirmed final file path for the current download after it has
  // been moved to the user's Downloads directory, or an empty path if the move
  // has not completed or the download is not stored locally.
  const base::FilePath& GetDownloadTaskFinalFilePath() const;

  // Returns `true` after Download() was called, `false` after the task was
  // cancelled.
  bool has_download_task() const { return task_.get(); }

  // Returns the currently active download task.
  web::DownloadTask* GetActiveDownloadTask();

  // Sets the delegate. The tab helper will no-op if the delegate is nil.
  void SetDelegate(id<DownloadManagerTabHelperDelegate> delegate);

  // Sets the snackbar handler.
  void SetSnackbarHandler(id<SnackbarCommands> snackbar_handler);

  // Displays a snackbar when download is restricted.
  virtual void ShowRestrictDownloadSnackbar();

  // Starts the current download task. Asserts that `task == task_`.
  virtual void StartDownload(web::DownloadTask* task);

  // Cleans up current download resources if any and notifies delegate.
  void CleanupCurrentDownload();

  // Sets whether the Download toolbar should adapt to the fullscreen state.
  virtual void AdaptToFullscreen(bool adapt_to_fullscreen);

  // Returns whether `scanning_resources_` is currently processing the
  // download.
  bool IsScannerProcessing() const;

  // Set the scanner processing state for testing purposes.
  void SetIsScannerProcessingForTesting(bool processing);  // IN-TEST

  // Returns whether `task_` still needs to be saved to Drive.
  bool WillDownloadTaskBeSavedToDrive() const;

 protected:
  // Allow subclassing from DownloadManagerTabHelper for testing purposes.
  explicit DownloadManagerTabHelper(web::WebState* web_state);

 private:
  friend class DownloadManagerTabHelperTest;
  friend class web::WebStateUserData<DownloadManagerTabHelper>;

  // web::WebStateObserver overrides:
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void WasShown(web::WebState* web_state) override;
  void WasHidden(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // web::DownloadTaskObserver overrides:
  void OnDownloadUpdated(web::DownloadTask* task) override;

  // Assigns `task` to `task_`; replaces the current download if exists;
  // instructs the delegate that download has started.
  void DidCreateDownload(std::unique_ptr<web::DownloadTask> task);

  // When a new download is started while another is in progress, the delegate
  // is queried to know how to proceed. This method is passed as callback to
  // the delegate and is invoked with the decision made by the user.
  void OnDownloadPolicyDecision(std::unique_ptr<web::DownloadTask> task,
                                NewDownloadPolicy policy);

  // Use `user_documents_path` as the download file destination. Ignored if
  // `task` no longer matches the current download.
  void UseAvailableUserDocumentsPath(base::WeakPtr<web::DownloadTask> task,
                                     base::FilePath user_documents_path);

  // Moves the downloaded file to `user_documents_path` if it exists. Ignored if
  // `task` no longer matches the current download.
  void MoveToUserDocumentsIfFileExists(base::WeakPtr<web::DownloadTask> task,
                                       base::FilePath task_path,
                                       base::FilePath user_documents_path,
                                       bool file_exists);

  // Called when the file move operation completes. Ignored if `task` no longer
  // matches the current download.
  void MoveComplete(base::WeakPtr<web::DownloadTask> task,
                    bool move_completed,
                    const std::string& download_id,
                    const base::FilePath& source_path,
                    const base::FilePath& final_path);

  // Begins the Auto-deletion enrollment process for the given task if enabled.
  void MaybeEnrollFileForAutoDeletion(web::DownloadTask* task);

  // Sets the download path for Auto-deletion for `task` if enabled.
  void MaybeSetDownloadPathForAutoDeletion(const web::DownloadTask* task,
                                           const base::FilePath& path);

  // Move the download to user selected location if `shouldProceed` is set as
  // true, otherwise clean up the current download task. The result is ignored
  // if `task` no longer matches the current download.
  void MaybeMoveDownloadToDownloadsDirectory(
      base::WeakPtr<web::DownloadTask> task,
      bool shouldProceed);

  // Process the complete download task. Move the download item to the user
  // selected location if it's not to be saved to google drive, otherwise stop
  // the process.
  void ProcessCompleteDownloadTask();

  // Returns the DownloadFileService instance.
  DownloadFileService* GetDownloadFileService();

  raw_ptr<web::WebState> web_state_ = nullptr;
  __weak id<DownloadManagerTabHelperDelegate> delegate_ = nil;
  __weak id<SnackbarCommands> snackbar_handler_ = nil;
  std::unique_ptr<web::DownloadTask> task_;
  std::unique_ptr<enterprise_connectors::FileDownloadScanningResources>
      scanning_resources_;
  // Confirmed destination path for `task_` after `MoveComplete()` succeeds.
  base::FilePath task_final_file_path_;
  bool delegate_started_ = false;
  bool is_processing_for_testing_ = false;
  // Tracks whether completion processing has been initiated for the current
  // download task. This prevents duplicate triggers of
  // `ProcessCompleteDownloadTask` when subsequent properties (such as bytes)
  // are updated while the current task remains in the `kComplete` state.
  // This is reset to false in `CleanupCurrentDownload()`.
  bool has_processed_complete_task_ = false;

  base::WeakPtrFactory<DownloadManagerTabHelper> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_MANAGER_TAB_HELPER_H_
