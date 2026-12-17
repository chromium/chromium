// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_BACKGROUND_DOWNLOADER_WIN_H_
#define COMPONENTS_UPDATE_CLIENT_BACKGROUND_DOWNLOADER_WIN_H_

#include <windows.h>

#include <bits.h>
#include <stddef.h>
#include <wrl/client.h>

#include <atomic>
#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/pass_key.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace update_client {

class BackgroundDownloaderWinMockTest;

// Implements a downloader in terms of the BITS service. The public interface
// of this class and the CrxDownloader overrides are expected to be called
// from the main sequence. The rest of the class code runs on a sequenced
// task runner which is initialized by default as an MTA by the thread pool.
//
// This class manages a COM client for Windows BITS. The client uses polling,
// triggered by an one-shot timer, to get state updates from BITS. Since the
// timer has sequence affinity for the main sequence, the callbacks from the
// timer are delegated to a sequenced task runner, which handles all client COM
// interaction with the BITS service.
class BackgroundDownloader : public CrxDownloader {
 public:
  // Creates an `IBackgroundCopyManager` instance on the COM sequence.
  using BitsManagerFactory = base::RepeatingCallback<HRESULT(
      Microsoft::WRL::ComPtr<IBackgroundCopyManager>*)>;

  // Constructs a BITS downloader. When `allow_updates_on_metered_connection`
  // is false, jobs use unmetered-only BITS cost flags.
  BackgroundDownloader(scoped_refptr<CrxDownloader> successor,
                       const std::string& prod_id,
                       bool allow_updates_on_metered_connection);

  // Constructs a BITS downloader with a custom `BitsManagerFactory` for tests.
  // See the public constructor above for `allow_updates_on_metered_connection`.
  BackgroundDownloader(base::PassKey<BackgroundDownloaderWinMockTest>,
                       scoped_refptr<CrxDownloader> successor,
                       const std::string& prod_id,
                       bool allow_updates_on_metered_connection,
                       BitsManagerFactory bits_manager_factory);

 private:
  friend class BackgroundDownloaderWinTest;
  friend class BackgroundDownloaderWinMockTest;
  FRIEND_TEST_ALL_PREFIXES(BackgroundDownloaderWinTest, CleansStaleDownloads);
  FRIEND_TEST_ALL_PREFIXES(BackgroundDownloaderWinTest, RetainsRecentDownloads);

  BackgroundDownloader(scoped_refptr<CrxDownloader> successor,
                       const std::string& prod_id,
                       bool allow_updates_on_metered_connection,
                       BitsManagerFactory bits_manager_factory);

  // Overrides for CrxDownloader.
  ~BackgroundDownloader() override;
  CancelCallback DoStartDownload(const GURL& url) override;

  // Called asynchronously on the |com_task_runner_| at different stages during
  // the download. |OnDownloading| can be called multiple times.
  // |EndDownload| switches the execution flow from the |com_task_runner_| to
  // the main sequence.
  void BeginDownload(const GURL& url);
  void OnDownloading();
  void EndDownload(HRESULT hr);

  HRESULT BeginDownloadHelper(const GURL& url);

  // Handles the job state transitions to a final state. Returns true always
  // since the download has reached a final state and no further processing for
  // this download is needed.
  bool OnStateTransferred();
  bool OnStateError();
  bool OnStateCancelled();
  bool OnStateAcknowledged();

  // Handles the transition to a transient state where the job is in the
  // queue but not actively transferring data. Returns true if the download has
  // been in this state for too long and it will be abandoned, or false, if
  // further processing for this download is needed.
  bool OnStateQueued();

  // Handles the job state transition to a transient error state, which may or
  // may not be considered final, depending on the error. Returns true if
  // the state is final, or false, if the download is allowed to continue.
  bool OnStateTransientError();

  // Handles the job state corresponding to transferring data. Returns false
  // always since this is never a final state.
  bool OnStateTransferring();

  void StartTimer();
  void OnTimer();
  // Cancels the active attempt on the main sequence with `mode`, stopping the
  // polling timer and posting `CancelOnComSequence()`.
  void Cancel(CancelMode mode);
  // Stops polling and suspends or purges the active BITS job on
  // `com_task_runner_` according to `mode`, then completes with `CANCELLED`.
  // When `FAILED(cost_error)`, records `cost_error` in `DownloadMetrics::error`
  // and `Result::extra_code1`.
  void CancelOnComSequence(CancelMode mode, HRESULT cost_error = S_OK);
  // Configures BITS cost flags on `job`. If `is_reopened` is true and metered
  // updates are allowed, resets restricted flags previously set by Chrome to
  // standard flags.
  void ConfigureJobCostPolicy(IBackgroundCopyJob* job, bool is_reopened);

  // Queues a BITS job for `url` and configures its cost policy.
  HRESULT QueueBitsJob(const GURL& url,
                       Microsoft::WRL::ComPtr<IBackgroundCopyJob>* job);
  // Creates or opens a job for `url`. Returns `S_OK` if a new job was created
  // or `S_FALSE` if an existing job for `url` was found in the BITS queue.
  HRESULT CreateOrOpenJob(const GURL& url,
                          Microsoft::WRL::ComPtr<IBackgroundCopyJob>* job);
  HRESULT InitializeNewJob(
      const Microsoft::WRL::ComPtr<IBackgroundCopyJob>& job,
      const GURL& url);

  // Returns true if at the time of the call, it appears that the job
  // has not been making progress toward completion.
  bool IsStuck();

  // Makes the downloaded file available to the caller by renaming the
  // temporary file to its destination and removing it from the BITS queue.
  HRESULT CompleteJob();

  // Returns the number of jobs in the BITS queue which were created by this
  // downloader.
  HRESULT GetBackgroundDownloaderJobCount(size_t* num_jobs);

  // Cleans up incompleted jobs that are too old.
  void CleanupStaleJobs();

  // Perform a best-effort cleanup up downloads that are too old.
  void CleanupStaleDownloads();

  // This sequence checker is bound to the main sequence.
  SEQUENCE_CHECKER(sequence_checker_);
  SEQUENCE_CHECKER(com_sequence_checker_);

  // Executes blocking COM calls to BITS.
  scoped_refptr<base::SequencedTaskRunner> com_task_runner_;

  // The timer has sequence affinity. This member is created and destroyed
  // on the main task runner.
  std::unique_ptr<base::OneShotTimer> timer_;

  // Valid only in the MTA associated with `com_task_runner_`;
  Microsoft::WRL::ComPtr<IBackgroundCopyManager> bits_manager_;
  Microsoft::WRL::ComPtr<IBackgroundCopyJob> job_;

  // Contains the time when the download of the current url has started.
  base::TimeTicks download_start_time_;

  // Contains the time when the BITS job is last seen making progress.
  base::TimeTicks job_stuck_begin_time_;

  // Contains the path of the downloaded file if the download was successful.
  base::FilePath response_;

  // Used as a prefix for temporary directories.
  const base::FilePath::StringType prod_id_;

  const bool allow_updates_on_metered_connection_;
  const BitsManagerFactory bits_manager_factory_;

  // Main-sequence flag deduplicating `Cancel()` and guarding `StartTimer()`.
  bool is_attempt_cancelled_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  // Written on the main sequence and read on `com_task_runner_` to stop COM
  // work.
  std::atomic<bool> cancel_requested_{false};
  // `com_task_runner_`-only flag ensuring at-most-once completion per attempt.
  bool is_attempt_active_ GUARDED_BY_CONTEXT(com_sequence_checker_) = false;
  // `com_task_runner_`-only flag set when the current attempt observes
  // `BG_E_BLOCKED_BY_COST_TRANSFER_POLICY` in `TRANSIENT_ERROR`.
  bool blocked_by_cost_policy_ GUARDED_BY_CONTEXT(com_sequence_checker_) =
      false;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_BACKGROUND_DOWNLOADER_WIN_H_
