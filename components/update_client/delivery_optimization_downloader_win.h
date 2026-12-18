// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_DELIVERY_OPTIMIZATION_DOWNLOADER_WIN_H_
#define COMPONENTS_UPDATE_CLIENT_DELIVERY_OPTIMIZATION_DOWNLOADER_WIN_H_

#include <unknwn.h>
#include <windows.h>

#include <deliveryoptimization.h>
#include <stddef.h>
#include <stdint.h>
#include <wrl/client.h>

#include <atomic>
#include <memory>
#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/pass_key.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

class GURL;

namespace update_client {

class DeliveryOptimizationDownloaderWinMockTest;

// When enabled, the Windows CRX downloader chain is
// Delivery Optimization -> BITS -> URL fetcher, instead of BITS -> URL fetcher.
// Delivery Optimization is probed at run time: if the service or its COM
// class is not available on the host, the download is handed over to the
// successor (BITS) transparently.
BASE_DECLARE_FEATURE(kDeliveryOptimizationDownloader);

// Implements a downloader in terms of the Windows Delivery Optimization (DO)
// service. The public interface of this class and the CrxDownloader overrides
// are expected to be called from the main sequence. The rest of the class code
// runs on a sequenced task runner which is initialized by default as an MTA by
// the thread pool.
//
// The design mirrors the BITS-based BackgroundDownloader: the class manages a
// COM client for DO and uses polling, triggered by an one-shot timer, to get
// state updates. Since the timer has sequence affinity for the main sequence,
// the callbacks from the timer are delegated to a sequenced task runner, which
// handles all client COM interaction with the DO service.
class DeliveryOptimizationDownloader : public CrxDownloader {
 public:
  // Creates an `IDOManager` instance with its proxy blanket configured on
  // the COM sequence.
  using DeliveryOptimizationManagerFactory =
      base::RepeatingCallback<HRESULT(Microsoft::WRL::ComPtr<IDOManager>*)>;

  // Applies the COM impersonation proxy blanket to an `IDODownload` proxy.
  using ProxyBlanketSetter = base::RepeatingCallback<HRESULT(IUnknown*)>;

  // Constructs a Delivery Optimization downloader. When
  // `allow_updates_on_metered_connection` is false, downloads are configured
  // with `DODownloadCostPolicy_Unrestricted`.
  DeliveryOptimizationDownloader(scoped_refptr<CrxDownloader> successor,
                                 const std::string& prod_id,
                                 bool allow_updates_on_metered_connection);

  // Constructs a Delivery Optimization downloader with custom
  // `DeliveryOptimizationManagerFactory` and `ProxyBlanketSetter` callbacks
  // for tests.
  DeliveryOptimizationDownloader(
      base::PassKey<DeliveryOptimizationDownloaderWinMockTest>,
      scoped_refptr<CrxDownloader> successor,
      const std::string& prod_id,
      bool allow_updates_on_metered_connection,
      DeliveryOptimizationManagerFactory do_manager_factory,
      ProxyBlanketSetter proxy_blanket_setter);

  // Pure helpers used by the state machine. Exposed for testing.
  //
  // Returns the status code from a given HRESULT, if the HRESULT encodes an
  // HTTP status (HTTP_E_STATUS_* codes), or 0 otherwise.
  static int GetHttpStatusFromHresult(HRESULT error);

  // Returns the failure HRESULT associated with a download status, if any. DO
  // reports its own DO_E_* code in |Error| and often places the underlying
  // error, such as an HTTP_E_STATUS_* code, in |ExtendedError|. |Error| takes
  // precedence; |ExtendedError| is consulted when |Error| is not a failure.
  // Returns S_OK if neither field is a failure.
  static HRESULT GetDownloadError(const DO_DOWNLOAD_STATUS& status);

  // Returns the number of bytes downloaded and bytes to download for the
  // download. If the values are not known or if an error has occurred, a
  // value of -1 is reported.
  static void GetDownloadByteCount(const DO_DOWNLOAD_STATUS& status,
                                   int64_t* downloaded_bytes,
                                   int64_t* total_bytes);

  // Returns true if `error` comes from an HTTP response whose status
  // `DODownloadProperty_HttpStatusCode` may reflect.
  static bool IsHttpRelatedError(HRESULT error);

  // Returns true if a download paused with `error` and `extended_error` must
  // not be resumed (`http_status` is 0 if unknown). Returns false if neither
  // `error` nor `extended_error` is a failure. The catch-all
  // `HTTP_E_STATUS_UNEXPECTED` and `HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR`
  // codes are treated as non-retryable only when `bytes_transferred == 0`, so
  // a transient error mid-download does not discard partial progress.
  static bool IsNonRetryablePausedError(HRESULT error,
                                        HRESULT extended_error,
                                        int http_status,
                                        uint64_t bytes_transferred = 0);

  // Returns true if the url should be marked handled and not retried by
  // successors (download succeeded, or the server returned 5xx or a 429
  // reported by DO). `error` is the overall download result (`SUCCEEDED(error)`
  // counts as handled regardless of `extended_error`, while `DO_SIZE_MISMATCH`
  // always returns false so successors can retry the url); `http_status` is 0
  // if unknown.
  static bool IsDownloadHandled(HRESULT error,
                                HRESULT extended_error,
                                int http_status);

  // Returns true if both `expected_size` and `total_bytes` are positive and
  // differ, indicating that DO observed a different payload length (for example
  // a compressed Content-Range on its initial probe).
  static bool IsUnexpectedTotalSize(int64_t total_bytes, int64_t expected_size);

  // Returns true if `transferring_begin_time` is non-null and `now` is past the
  // 0-byte transferring stall timeout from `transferring_begin_time`.
  static bool IsZeroByteTransferringStuck(
      base::TimeTicks transferring_begin_time,
      base::TimeTicks now);

 private:
  friend class DeliveryOptimizationDownloaderWinTest;
  friend class DeliveryOptimizationDownloaderWinMockTest;
  FRIEND_TEST_ALL_PREFIXES(DeliveryOptimizationDownloaderWinTest,
                           CleansStaleDownloads);
  FRIEND_TEST_ALL_PREFIXES(DeliveryOptimizationDownloaderWinTest,
                           RetainsRecentDownloads);

  DeliveryOptimizationDownloader(
      scoped_refptr<CrxDownloader> successor,
      const std::string& prod_id,
      bool allow_updates_on_metered_connection,
      DeliveryOptimizationManagerFactory do_manager_factory,
      ProxyBlanketSetter proxy_blanket_setter);

  // Overrides for CrxDownloader.
  ~DeliveryOptimizationDownloader() override;
  CancelCallback DoStartDownload(const GURL& url) override;

  // Called asynchronously on `com_task_runner_` at different stages during
  // the download. `OnDownloading()` can be called multiple times.
  // `EndDownload()` and `CancelOnComSequence()` switch execution back from
  // `com_task_runner_` to the main sequence. `http_status` may be provided by
  // callers which have already retrieved the HTTP status of the download.
  void BeginDownload(const GURL& url, int64_t expected_size);
  void OnDownloading();
  void EndDownload(HRESULT hr, std::optional<int> http_status = std::nullopt);

  HRESULT BeginDownloadHelper(const GURL& url);

  // Handles the download state transitions to a final state. Returns true
  // always since the download has reached a final state and no further
  // processing for this download is needed.
  bool OnStateTransferred();
  bool OnStateAborted(const DO_DOWNLOAD_STATUS& status);
  bool OnStateFinalized();

  // Handles the transition to a transient state where the download has been
  // started but is not actively transferring data. Returns true if the
  // download has been in this state for too long and it will be abandoned, or
  // false, if further processing for this download is needed.
  bool OnStateCreated();

  // Handles a download state unknown to this module. Returns true if the
  // download has been in this state for too long and it will be abandoned, or
  // false, if further processing for this download is needed.
  bool OnStateUnknown();

  // Handles the download state transition to the paused state, which DO enters
  // on demand or after a transient error. The state may or may not be
  // considered final, depending on the error. Returns true if the state is
  // final, or false, if the download is allowed to continue.
  bool OnStatePaused(const DO_DOWNLOAD_STATUS& status);

  // Handles the download state corresponding to transferring data. Returns true
  // if the download is ended early (due to a size mismatch or stall timeout),
  // or false to keep polling.
  bool OnStateTransferring(const DO_DOWNLOAD_STATUS& status);

  void StartTimer();
  void OnTimer();

  // Cancels the active attempt on the main sequence with `mode`, stopping the
  // polling timer and posting `CancelOnComSequence()`.
  void Cancel(CancelMode mode);

  // If a COM attempt is active on `com_task_runner_`, pauses or aborts
  // `download_` according to `mode`, releases COM handles, and completes with
  // `CrxDownloaderError::CANCELLED`. When `FAILED(cost_error)`, records
  // `cost_error` in `DownloadMetrics::error` and `Result::extra_code1`.
  void CancelOnComSequence(CancelMode mode, HRESULT cost_error = S_OK);

  // Configures `DODownloadProperty_CostPolicy` on `download` without retaining
  // it; returns `E_POINTER` if `download` is null. If `is_reopened` is true,
  // queries the current property first and skips redundant `SetProperty()`
  // calls.
  HRESULT ConfigureDownloadCostPolicy(IDODownload* download, bool is_reopened);

  // Queues and starts or resumes a DO download for `url` after configuring its
  // cost policy. Writes `*download` on `S_OK`, and also when preserving a
  // reopened cost-blocked partial download so a racing cancel can clean it up.
  HRESULT QueueDownload(const GURL& url,
                        Microsoft::WRL::ComPtr<IDODownload>* download);

  // Creates or opens a usable download for `url` and configures its cost
  // policy. On success, overwrites `download`, `is_reopened`, and `status`
  // (populated from DO when `is_reopened` is true, zero-initialized
  // otherwise); leaves them untouched on failure.
  HRESULT CreateAndConfigureDownload(
      const GURL& url,
      Microsoft::WRL::ComPtr<IDODownload>& download,
      bool& is_reopened,
      DO_DOWNLOAD_STATUS& status);

  // Creates or opens a download for `url`. Returns `S_OK` if a new download
  // was created or `S_FALSE` if an existing download for `url` was found in
  // the DO queue.
  HRESULT CreateOrOpenDownload(const GURL& url,
                               Microsoft::WRL::ComPtr<IDODownload>* download);
  HRESULT InitializeNewDownload(IDODownload* download, const GURL& url);

  // Returns true if at the time of the call, it appears that the download
  // has not been making progress toward completion.
  bool IsStuck();

  // Caches the download status and the byte counts it reports, so that they
  // are available for reporting after the download has been finalized.
  void RecordStatus(const DO_DOWNLOAD_STATUS& status);

  // Makes the downloaded file available to the caller by finalizing the
  // download and picking up its local path.
  HRESULT CompleteDownload();

  // Returns the number of downloads in the DO queue which were created by this
  // downloader.
  HRESULT GetDownloaderDownloadCount(size_t* num_downloads);

  // Cleans up incompleted downloads that are too old.
  void CleanupStaleJobs();

  // Performs a best-effort cleanup of downloads that are too old.
  void CleanupStaleDownloads();

  // This sequence checker is bound to the main sequence.
  SEQUENCE_CHECKER(sequence_checker_);
  SEQUENCE_CHECKER(com_sequence_checker_);

  // Executes blocking COM calls to DO.
  scoped_refptr<base::SequencedTaskRunner> com_task_runner_;

  // The timer has sequence affinity. This member is created and destroyed
  // on the main task runner.
  std::unique_ptr<base::OneShotTimer> timer_;

  // Next polling delay for `timer_`; accessed only on the main sequence.
  base::TimeDelta polling_interval_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Valid only in the MTA associated with `com_task_runner_`;
  Microsoft::WRL::ComPtr<IDOManager> do_manager_;
  Microsoft::WRL::ComPtr<IDODownload> download_;

  // Expected payload size in bytes for the current download, or -1 if unknown.
  int64_t expected_size_ = -1;

  // Contains the time when the download of the current url has started.
  base::TimeTicks download_start_time_;

  // Contains the time when the DO download is last seen making progress, and
  // the number of bytes transferred at that time. The download only counts as
  // making progress when the number of bytes transferred grows.
  base::TimeTicks job_stuck_begin_time_;
  int64_t stuck_baseline_bytes_ = 0;

  // Time when the current download entered `DODownloadState_Transferring` with
  // zero bytes transferred after the total size is known, or null if not
  // currently in that state.
  base::TimeTicks zero_byte_transferring_begin_time_;

  // Contains the time when the download was last resumed after a transient
  // error, so that resumes are rate limited.
  base::TimeTicks last_resume_time_;

  // The last download status retrieved from DO, and the largest byte counts
  // seen so far. These are retained for reporting since a finalized download
  // may no longer report its byte counts.
  std::optional<DO_DOWNLOAD_STATUS> last_status_;
  int64_t downloaded_bytes_ = -1;
  int64_t total_bytes_ = -1;

  // Contains the path of the downloaded file if the download was successful.
  base::FilePath response_;

  // Used as a prefix for temporary directories.
  const base::FilePath::StringType prod_id_;

  // True if updates are permitted while the device is on a metered connection.
  const bool allow_updates_on_metered_connection_;

  // Creates `do_manager_` with its proxy blanket configured on
  // `com_task_runner_`.
  const DeliveryOptimizationManagerFactory do_manager_factory_;

  // Configures the COM impersonation proxy blanket on `IDODownload` proxies.
  const ProxyBlanketSetter proxy_blanket_setter_;

  // True if the current attempt has been cancelled on the main sequence.
  bool is_attempt_cancelled_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // True once the current attempt has been cancelled. Shared via atomic rather
  // than message passing so queued `BeginDownload()` / `OnDownloading()` tasks
  // on `com_task_runner_` can bail out before issuing blocking COM calls such
  // as `CreateDownload()` or `GetStatus()`.
  std::atomic<bool> cancel_requested_ = false;

  // True while an attempt is active on `com_task_runner_` and has not yet
  // completed or been cancelled.
  bool is_com_attempt_active_ GUARDED_BY_CONTEXT(com_sequence_checker_) = false;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_DELIVERY_OPTIMIZATION_DOWNLOADER_WIN_H_
