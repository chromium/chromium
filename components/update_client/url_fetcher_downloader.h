// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_URL_FETCHER_DOWNLOADER_H_
#define COMPONENTS_UPDATE_CLIENT_URL_FETCHER_DOWNLOADER_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/network.h"

class GURL;

namespace update_client {

namespace metrics {
enum class UrlFetcherResumeOutcome;
}  // namespace metrics

BASE_DECLARE_FEATURE(kUrlFetcherPartialDownloadResume);

// Implements a CRX downloader using a NetworkFetcher object.
class UrlFetcherDownloader : public CrxDownloader {
 public:
  UrlFetcherDownloader(
      scoped_refptr<CrxDownloader> successor,
      scoped_refptr<NetworkFetcherFactory> network_fetcher_factory,
      const std::string& app_id,
      const std::string& prod_id,
      std::optional<base::FilePath> download_cache_root);
  UrlFetcherDownloader(const UrlFetcherDownloader&) = delete;
  UrlFetcherDownloader& operator=(const UrlFetcherDownloader&) = delete;

 private:
  struct DownloadDirSetup;
  struct DownloadOutcome;

  friend class UrlFetcherDownloaderTest;
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest,
                           CancelBeforeDownloadDirCreated);
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest, CancelTwice);
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest, NoNetworkFetcher);
  FRIEND_TEST_ALL_PREFIXES(
      UrlFetcherDownloaderTest,
      SynchronousFetcherCompletionDefersDeletionAndIgnoresCancel);
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest,
                           SymlinkedPartialRootFallsBackToTempDir);

  // Prepares the partial cache or temporary download directory on a blocking
  // sequence.
  static DownloadDirSetup PrepareDownloadDir(
      const base::FilePath::StringType& prod_id,
      const std::string& app_id,
      const std::string& expected_hash,
      const std::string& url_filename,
      std::optional<base::FilePath> download_cache_root,
      bool use_partial_cache);

  // Overrides for CrxDownloader.
  ~UrlFetcherDownloader() override;
  CancelCallback DoStartDownload(const GURL& url) override;

  // Starts fetching `url` using `setup`, or completes with an error if
  // cancelled or `setup.download_dir` is empty.
  void StartUrlFetch(const GURL& url, DownloadDirSetup setup);
  void OnNetworkFetcherComplete(int net_error, int64_t content_size);
  // Cleans up the fetcher and proceeds to finalization.
  void OnResumableDownloadComplete(
      NetworkFetcher::ResumableDownloadResult fetch_result);
  // Computes the result and metrics for the finished attempt.
  DownloadOutcome ComputeOutcome(
      const NetworkFetcher::ResumableDownloadResult& fetch_result);
  // Sequences cleanup before invoking `CompleteDownload()`.
  void FinalizeDownload(NetworkFetcher::ResumableDownloadResult fetch_result);
  // Re-checks `CancelMode::kDeletePartialDownload`, records resume metrics,
  // and notifies `OnDownloadComplete()`.
  void CompleteDownload(
      bool is_handled,
      Result result,
      DownloadMetrics download_metrics,
      std::optional<metrics::UrlFetcherResumeOutcome> resume_outcome,
      bool purged_for_delete_cancel);
  void OnResponseStarted(int response_code, int64_t content_length);
  void OnDownloadProgress(int64_t current);
  void Cancel(CancelMode mode);

  SEQUENCE_CHECKER(sequence_checker_);

  scoped_refptr<NetworkFetcherFactory> network_fetcher_factory_;
  const std::string app_id_;
  const base::FilePath::StringType prod_id_;
  const std::optional<base::FilePath> download_cache_root_;
  std::unique_ptr<NetworkFetcher> network_fetcher_;
  // True once a fetcher was created for this attempt; retained after deferred
  // fetcher deletion so FinalizeDownload() distinguishes NO_NETWORK_FETCHER.
  bool network_fetcher_created_ = false;
  bool use_partial_cache_ = false;

  // Contains a temporary download directory or partial hash directory for the
  // downloaded file.
  base::FilePath download_dir_;

  // Contains the file path to the downloaded file.
  base::FilePath file_path_;

  base::TimeTicks download_start_time_;

  base::OnceClosure cancel_callback_;
  std::optional<CancelMode> cancel_mode_;

  int response_code_ = -1;
  // Cached prefix size at attempt start; retained if HTTP 200 resets
  // `resumed_bytes_`.
  int64_t initial_resumed_bytes_ = 0;
  int64_t resumed_bytes_ = 0;
  int64_t total_bytes_ = -1;
  // Bytes received in the current transfer attempt (excluding
  // `resumed_bytes_`), as last reported by the network fetcher.
  int64_t downloaded_bytes_ = -1;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_URL_FETCHER_DOWNLOADER_H_
