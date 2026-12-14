// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_URL_FETCHER_DOWNLOADER_H_
#define COMPONENTS_UPDATE_CLIENT_URL_FETCHER_DOWNLOADER_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"

class GURL;

namespace update_client {

class NetworkFetcher;
class NetworkFetcherFactory;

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
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest,
                           CancelBeforeDownloadDirCreated);
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest, CancelTwice);
  FRIEND_TEST_ALL_PREFIXES(UrlFetcherDownloaderTest, NoNetworkFetcher);
  FRIEND_TEST_ALL_PREFIXES(
      UrlFetcherDownloaderTest,
      SynchronousFetcherCompletionDefersDeletionAndIgnoresCancel);

  // Overrides for CrxDownloader.
  ~UrlFetcherDownloader() override;
  CancelCallback DoStartDownload(const GURL& url) override;

  // Starts fetching `url` into `download_dir`, or completes with an error if
  // cancelled or `download_dir` is empty.
  void StartUrlFetch(const GURL& url, base::FilePath download_dir);
  void OnNetworkFetcherComplete(int net_error, int64_t content_size);
  void OnResponseStarted(int response_code, int64_t content_length);
  void OnDownloadProgress(int64_t content_length);
  void Cancel(CancelMode mode);

  SEQUENCE_CHECKER(sequence_checker_);

  scoped_refptr<NetworkFetcherFactory> network_fetcher_factory_;
  // TODO(crbug.com/584520346): Read `app_id_` and `download_cache_root_` for
  // resumable partial downloads in crrev.com/c/8864611.
  const std::string app_id_;
  const base::FilePath::StringType prod_id_;
  const std::optional<base::FilePath> download_cache_root_;
  std::unique_ptr<NetworkFetcher> network_fetcher_;

  // Contains a temporary download directory for the downloaded file.
  base::FilePath download_dir_;

  // Contains the file path to the downloaded file.
  base::FilePath file_path_;

  base::TimeTicks download_start_time_;

  base::OnceClosure cancel_callback_;
  bool cancelled_ = false;

  int response_code_ = -1;
  int64_t total_bytes_ = -1;
  // The bytes downloaded so far, as last reported by the network fetcher.
  int64_t downloaded_bytes_ = -1;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_URL_FETCHER_DOWNLOADER_H_
