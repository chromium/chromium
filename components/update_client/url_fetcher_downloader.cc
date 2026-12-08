// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/url_fetcher_downloader.h"

#include <stdint.h>

#include <memory>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/network.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "url/gurl.h"

namespace update_client {

UrlFetcherDownloader::UrlFetcherDownloader(
    scoped_refptr<CrxDownloader> successor,
    scoped_refptr<NetworkFetcherFactory> network_fetcher_factory,
    const std::string& prod_id)
    : CrxDownloader(std::move(successor)),
      network_fetcher_factory_(network_fetcher_factory),
      prod_id_(update_client::UTF8ToStringType(prod_id)) {}

UrlFetcherDownloader::~UrlFetcherDownloader() = default;

CancelCallback UrlFetcherDownloader::DoStartDownload(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, kTaskTraits,
      base::BindOnce(&UrlFetcherDownloader::CreateDownloadDir, this),
      base::BindOnce(&UrlFetcherDownloader::StartURLFetch, this, url));
  return base::BindOnce(&UrlFetcherDownloader::Cancel, this);
}

void UrlFetcherDownloader::CreateDownloadDir() {
  CreateTempDirectory(
      base::StrCat({prod_id_, FILE_PATH_LITERAL("_chrome_url_fetcher_")}),
      &download_dir_);
}

void UrlFetcherDownloader::StartURLFetch(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  download_start_time_ = base::TimeTicks::Now();

  if (cancelled_ || download_dir_.empty()) {
    // Nothing to fetch: report through the single completion path, which
    // derives the error from the state rather than from these arguments.
    OnNetworkFetcherComplete(/*net_error=*/-1, /*content_size=*/-1);
    return;
  }

  file_path_ = download_dir_.AppendUTF8(url.ExtractFileName());
  network_fetcher_ = network_fetcher_factory_->Create();
  if (!network_fetcher_) {
    // The completion path reports this as NO_NETWORK_FETCHER.
    OnNetworkFetcherComplete(/*net_error=*/-1, /*content_size=*/-1);
    return;
  }
  cancel_callback_ = network_fetcher_->DownloadToFile(
      url, file_path_,
      base::BindRepeating(&UrlFetcherDownloader::OnResponseStarted, this),
      base::BindRepeating(&UrlFetcherDownloader::OnDownloadProgress, this),
      base::BindOnce(&UrlFetcherDownloader::OnNetworkFetcherComplete, this));
}

void UrlFetcherDownloader::Cancel(CancelMode /*mode*/) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(crbug.com/584520346): Keep the partial download for
  // kKeepPartialDownload.
  if (cancelled_) {
    return;
  }
  cancelled_ = true;
  // If the fetch is in flight, the network fetcher reports its completion,
  // and OnNetworkFetcherComplete() reports the cancellation. If it has not
  // started yet, StartURLFetch() does.
  if (cancel_callback_) {
    std::move(cancel_callback_).Run();
  }
}

// The single completion path of a download. Every outcome ends here: success,
// a network or HTTP error, a missing download directory or network fetcher, or
// a cancellation.
void UrlFetcherDownloader::OnNetworkFetcherComplete(int net_error,
                                                    int64_t content_size) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const uint64_t download_time_ms =
      ElapsedMillisecondsSince(download_start_time_);

  // Consider a 5xx response from the server as an indication to terminate
  // the request and avoid overloading the server in this case.
  // is not accepting requests for the moment.
  int error = -1;
  int extra_code1 = 0;
  if (cancelled_) {
    error = std::to_underlying(CrxDownloaderError::CANCELLED);
  } else if (download_dir_.empty()) {
    error = std::to_underlying(CrxDownloaderError::NO_DOWNLOAD_DIR);
  } else if (!network_fetcher_) {
    error = std::to_underlying(CrxDownloaderError::NO_NETWORK_FETCHER);
  } else if (!net_error && response_code_ == 200) {
    error = 0;
  } else if (response_code_ != -1) {
    error = response_code_;
    extra_code1 = net_error;
  } else {
    error = net_error;
  }

  // A cancelled download is handled: CrxDownloader does not retry it.
  const bool is_handled = error == 0 || IsHttpServerError(error) || cancelled_;

  Result result = {.error = error, .extra_code1 = extra_code1};
  if (!error) {
    result.response = file_path_;
  }

  const DownloadMetrics download_metrics = {
      .url = url(),
      .downloader = DownloadMetrics::kUrlFetcher,
      .error = error,
      .extra_code1 = extra_code1,
      // A failed download reports -1, except a cancelled one, which reports
      // the bytes it received.
      .downloaded_bytes =
          error ? (cancelled_ ? downloaded_bytes_ : -1) : content_size,
      .total_bytes = total_bytes_,
      .download_time_ms = download_time_ms};

  VLOG(1) << (error ? "Download failed: " : "Download succeeded: ")
          << download_metrics << ", file: " << result.response;

  // Delete the download directory in the error cases.
  if (error && !download_dir_.empty()) {
    base::ThreadPool::PostTask(
        FROM_HERE, kTaskTraits,
        base::BindOnce(
            [](const base::FilePath& download_dir) {
              RetryFileOperation(&base::DeletePathRecursively, download_dir);
            },
            download_dir_));
  }

  main_task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&UrlFetcherDownloader::OnDownloadComplete, this,
                                is_handled, result, download_metrics));
  network_fetcher_ = nullptr;
}

// This callback is used to indicate that a download has been started.
void UrlFetcherDownloader::OnResponseStarted(int response_code,
                                             int64_t content_length) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  VLOG(1) << "url fetcher response started for: " << url().spec();

  response_code_ = response_code;
  total_bytes_ = content_length;
}

void UrlFetcherDownloader::OnDownloadProgress(int64_t current) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  downloaded_bytes_ = current;
  CrxDownloader::OnDownloadProgress(current, total_bytes_);
}

}  // namespace update_client
