// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_CRX_DOWNLOADER_H_
#define COMPONENTS_UPDATE_CLIENT_CRX_DOWNLOADER_H_

#include <stdint.h>

#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "components/update_client/cancellation.h"
#include "url/gurl.h"

namespace update_client {

// Defines a download interface for downloading components, with retrying on
// fallback urls in case of errors. This class implements a chain of
// responsibility design pattern. It can give successors in the chain a chance
// to handle a download request, until one of them succeeds, or there are no
// more urls or successors to try. A callback is always called at the end of
// the download, one time only.
// When multiple urls and downloaders exists, first all the urls are tried, in
// the order they are provided in the StartDownload function argument. After
// that, the download request is routed to the next downloader in the chain.
// The members of this class expect to be called from the main sequence only.
class CrxDownloader : public base::RefCountedThreadSafe<CrxDownloader> {
 public:
  struct DownloadMetrics {
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(CrxDownloaderType)
    enum Downloader {
      kNone = 0,
      kUrlFetcher = 1,
      kBits = 2,
      kBackgroundMac = 3,
      kDeliveryOptimization = 4,
      kMaxValue = kDeliveryOptimization,
    };
    // LINT.ThenChange(//tools/metrics/histograms/metadata/others/enums.xml:CrxDownloaderType)

    GURL url;

    Downloader downloader = kNone;

    int error = 0;
    int extra_code1 = 0;

    int64_t downloaded_bytes = -1;  // -1 means that the byte count is unknown.
    int64_t total_bytes = -1;

    uint64_t download_time_ms = 0;
  };

  // Contains the progress or the outcome of the download.
  struct Result {
    // Download error: 0 indicates success.
    int error = 0;
    int extra_code1 = 0;

    // Path of the downloaded file if the download was successful.
    base::FilePath response;
  };

  // The callback is posted only once, when the download is handled, regardless
  // of how many urls have been tried, and how many successors in the chain of
  // downloaders have handled the download.
  using DownloadCallback = base::OnceCallback<void(const Result& result)>;

  // The callback may be posted when progress is made during a download.
  // Since this class implements a chain of responsibility, the callback could
  // be invoked for different urls and different downloaders, as progress is
  // being made down the chain. |downloaded_bytes| and |total_bytes| contain the
  // number of bytes downloaded up to this point, and the number of bytes to
  // download (which is the size of the CRX). When the number of bytes is not
  // known, the values are -1.
  using ProgressCallback =
      base::RepeatingCallback<void(int64_t downloaded_bytes,
                                   int64_t total_bytes)>;

  CrxDownloader(const CrxDownloader&) = delete;
  CrxDownloader& operator=(const CrxDownloader&) = delete;

  // Starts the download. One instance of the class handles one download only.
  // One instance of CrxDownloader can only be started once, otherwise the
  // behavior is undefined. The callback gets invoked if the download can't
  // be started. |expected_hash| represents the SHA256 cryptographic hash of
  // the download payload, represented as a hexadecimal string. When
  // `expected_size` is positive, it specifies the expected payload size in
  // bytes (-1 means unknown). Returns a
  // callback that cancels the download and passes `CancelMode` to the attempt
  // in progress, whether for a fallback URL or in a successor downloader, if
  // that downloader supports it (Windows `BackgroundDownloader` and
  // `DeliveryOptimizationDownloader` support both modes, and
  // `UrlFetcherDownloader` supports both modes when configured with a download
  // cache and otherwise interrupts its transfer; the macOS
  // `BackgroundDownloader` does not yet support cancellation).
  // In any case, no other URL or successor downloader is tried afterwards, and
  // a cancelled download that fails completes with
  // `CrxDownloaderError::CANCELLED`. A downloader that can't interrupt its
  // transfer may still complete it: if the file passes the hash verification,
  // the download completes successfully so that the file remains available to
  // downloaders that cache it (such as the macOS `BackgroundDownloader`).
  CancelCallback StartDownloadFromUrl(const GURL& url,
                                      const std::string& expected_hash,
                                      ProgressCallback progress_callback,
                                      DownloadCallback download_callback,
                                      int64_t expected_size = -1);
  CancelCallback StartDownload(const std::vector<GURL>& urls,
                               const std::string& expected_hash,
                               ProgressCallback progress_callback,
                               DownloadCallback download_callback,
                               int64_t expected_size = -1);

  const std::vector<DownloadMetrics> download_metrics() const;

 protected:
  explicit CrxDownloader(scoped_refptr<CrxDownloader> successor = nullptr);
  virtual ~CrxDownloader();

  // Handles the fallback in the case of multiple urls and routing of the
  // download to the following successor in the chain. Derived classes must call
  // this function after each attempt at downloading the urls provided
  // in the StartDownload function.
  // In case of errors, `is_handled` indicates that the server failed or
  // rate-limited the request (for example, 5xx or 429) for the current url
  // and the url should not be retried down the chain to avoid adding to the
  // server's load. This url will be removed from the list of urls and never
  // tried again.
  void OnDownloadComplete(bool is_handled,
                          const Result& result,
                          const DownloadMetrics& download_metrics);

  // Calls the callback when progress is made.
  void OnDownloadProgress(int64_t downloaded_bytes, int64_t total_bytes);

  // Returns the url which is currently being downloaded from.
  GURL url() const;

  const std::string& expected_hash() const { return expected_hash_; }

  // Returns the expected payload size in bytes, or -1 if unknown.
  int64_t expected_size() const { return expected_size_; }
  scoped_refptr<base::SequencedTaskRunner> main_task_runner() const {
    return main_task_runner_;
  }

 private:
  friend class base::RefCountedThreadSafe<CrxDownloader>;

  // Returns a callback that cancels the download. Implementations that can
  // keep partial download state should keep it for
  // `CancelMode::kKeepPartialDownload`.
  virtual CancelCallback DoStartDownload(const GURL& url) = 0;

  void HandleDownloadError(bool is_handled,
                           const Result& result,
                           const DownloadMetrics& download_metrics);

  // Runs DoStartDownload() for `url` and keeps the cancellation callback of the
  // attempt, unless the attempt completed during the call.
  void StartAttempt(const GURL& url);

  // Cancels the download and passes `mode` to the attempt in progress.
  void CancelDownload(CancelMode mode);

  // Ends the download handled by this downloader with `result`.
  void FinishDownload(const Result& result);

  SEQUENCE_CHECKER(sequence_checker_);

  // Used to post callbacks to the main sequence.
  scoped_refptr<base::SequencedTaskRunner> main_task_runner_;

  std::vector<GURL> urls_;

  // The SHA256 hash of the download payload in hexadecimal format.
  std::string expected_hash_;

  // Expected payload size in bytes, or -1 if unknown.
  int64_t expected_size_ = -1;
  scoped_refptr<CrxDownloader> successor_;
  DownloadCallback download_callback_;
  ProgressCallback progress_callback_;

  std::vector<GURL>::iterator current_url_;

  std::vector<DownloadMetrics> download_metrics_;

  // True once the callback returned by StartDownload() has run.
  bool is_cancelled_ = false;

  // True while an attempt of this downloader is in progress, from
  // DoStartDownload() until OnDownloadComplete().
  bool is_attempt_in_progress_ = false;

  // Cancels the attempt in progress: the cancellation callback returned by
  // DoStartDownload() for the current URL, or the one returned by the
  // successor once the download is routed to it. Reset when an attempt of
  // this downloader completes, since it may retain this downloader.
  CancelCallback cancel_attempt_callback_;
};

std::ostream& operator<<(std::ostream& os,
                         CrxDownloader::DownloadMetrics::Downloader downloader);
std::ostream& operator<<(std::ostream& os,
                         const CrxDownloader::DownloadMetrics& metrics);

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_CRX_DOWNLOADER_H_
