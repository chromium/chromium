// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/crx_downloader.h"

#include <stdint.h>

#include <iterator>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_WIN)
#include "components/update_client/background_downloader_win.h"
#endif
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/network.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/update_client_metrics.h"
#include "components/update_client/url_fetcher_downloader.h"
#include "components/update_client/utils.h"
#include "url/gurl.h"

namespace update_client {

CrxDownloader::CrxDownloader(scoped_refptr<CrxDownloader> successor)
    : main_task_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
      successor_(std::move(successor)) {}

CrxDownloader::~CrxDownloader() {
  TRACE_EVENT("update_client", "CrxDownloader::~CrxDownloader",
              perfetto::TerminatingFlow::FromPointer(this));
}

GURL CrxDownloader::url() const {
  return current_url_ != urls_.end() ? *current_url_ : GURL();
}

const std::vector<CrxDownloader::DownloadMetrics>
CrxDownloader::download_metrics() const {
  std::vector<DownloadMetrics> retval = download_metrics_;
  if (successor_) {
    std::vector<DownloadMetrics> successor_metrics =
        successor_->download_metrics();
    retval.insert(retval.end(),
                  std::make_move_iterator(successor_metrics.begin()),
                  std::make_move_iterator(successor_metrics.end()));
  }
  return retval;
}

CancelCallback CrxDownloader::StartDownloadFromUrl(
    const GURL& url,
    const std::string& expected_hash,
    ProgressCallback progress_callback,
    DownloadCallback download_callback,
    int64_t expected_size) {
  std::vector<GURL> urls;
  urls.push_back(url);
  return StartDownload(urls, expected_hash, progress_callback,
                       std::move(download_callback), expected_size);
}

CancelCallback CrxDownloader::StartDownload(const std::vector<GURL>& urls,
                                            const std::string& expected_hash,
                                            ProgressCallback progress_callback,
                                            DownloadCallback download_callback,
                                            int64_t expected_size) {
  TRACE_EVENT("update_client", "CrxDownloader::StartDownload",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto error = CrxDownloaderError::NONE;
  if (urls.empty()) {
    error = CrxDownloaderError::NO_URL;
  } else if (expected_hash.empty()) {
    error = CrxDownloaderError::NO_HASH;
  }

  if (error != CrxDownloaderError::NONE) {
    main_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(std::move(download_callback),
                                  Result{.error = std::to_underlying(error)}));
    return base::DoNothing();
  }

  urls_ = urls;
  expected_hash_ = expected_hash;
  expected_size_ = expected_size > 0 ? expected_size : -1;
  current_url_ = urls_.begin();
  download_callback_ = std::move(download_callback);
  progress_callback_ = progress_callback;

  StartAttempt(*current_url_);
  return base::BindOnce(&CrxDownloader::CancelDownload, this);
}

void CrxDownloader::StartAttempt(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_attempt_in_progress_ = true;
  CancelCallback cancel_attempt_callback = DoStartDownload(url);
  if (is_attempt_in_progress_) {
    cancel_attempt_callback_ = std::move(cancel_attempt_callback);
  }
}

void CrxDownloader::CancelDownload(CancelMode mode) {
  TRACE_EVENT("update_client", "CrxDownloader::CancelDownload",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (is_cancelled_) {
    return;
  }
  is_cancelled_ = true;
  if (cancel_attempt_callback_) {
    std::move(cancel_attempt_callback_).Run(mode);
  }
}

void CrxDownloader::FinishDownload(const Result& result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  main_task_runner()->PostTask(
      FROM_HERE, base::BindOnce(std::move(download_callback_), result));
}

void CrxDownloader::OnDownloadComplete(
    bool is_handled,
    const Result& result,
    const DownloadMetrics& download_metrics) {
  TRACE_EVENT("update_client", "CrxDownloader::OnDownloadComplete",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // The attempt is over: a later cancellation must not run its callback.
  is_attempt_in_progress_ = false;
  cancel_attempt_callback_.Reset();

  if (result.error) {
    main_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&CrxDownloader::HandleDownloadError, this,
                                  is_handled, result, download_metrics));
    return;
  }

  CHECK_EQ(0, download_metrics.error);
  CHECK(is_handled);

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTaskTraits,
      base::BindOnce(
          // Verifies the hash of a CRX file. Returns NONE or BAD_HASH if
          // the hash of the CRX does not match the |expected_hash|. The input
          // file is deleted in case of errors.
          [](const base::FilePath& filepath, const std::string& expected_hash) {
            if (VerifyFileHash256(filepath, expected_hash)) {
              return CrxDownloaderError::NONE;
            }
            DeleteFileAndEmptyParentDirectory(filepath);
            return CrxDownloaderError::BAD_HASH;
          },
          result.response, expected_hash_),
      base::BindOnce(
          // Handles CRX verification result, and retries the download from
          // a different URL if the verification fails.
          [](scoped_refptr<CrxDownloader> downloader, Result result,
             DownloadMetrics download_metrics, CrxDownloaderError error) {
            if (error == CrxDownloaderError::NONE) {
              VLOG(1) << "Download succeeded: " << download_metrics
                      << ", file: " << result.response;
              downloader->download_metrics_.push_back(download_metrics);
              // This includes a cancelled download whose downloader could not
              // interrupt the transfer: the verified file is reported, which
              // keeps it available to downloaders that cache it, such as the
              // macOS background downloader.
              downloader->FinishDownload(result);
              return;
            }
            result.response.clear();
            result.error = std::to_underlying(error);
            download_metrics.error = result.error;
            downloader->main_task_runner()->PostTask(
                FROM_HERE,
                base::BindOnce(&CrxDownloader::HandleDownloadError, downloader,
                               true, result, download_metrics));
          },
          scoped_refptr<CrxDownloader>(this), result, download_metrics));
}

void CrxDownloader::OnDownloadProgress(int64_t downloaded_bytes,
                                       int64_t total_bytes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (progress_callback_.is_null()) {
    return;
  }

  progress_callback_.Run(downloaded_bytes, total_bytes);
}

void CrxDownloader::HandleDownloadError(
    bool is_handled,
    const Result& result,
    const DownloadMetrics& download_metrics) {
  TRACE_EVENT("update_client", "CrxDownloader::HandleDownloadError",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_NE(0, result.error);
  CHECK(result.response.empty());
  CHECK_NE(0, download_metrics.error);

  VLOG(1) << "Download failed: " << download_metrics;

  download_metrics_.push_back(download_metrics);

  // Prevent the downloader from attempting other URLs or falling back to
  // other downloader types (like BITS) once a cancellation is triggered.
  if (result.error == std::to_underlying(CrxDownloaderError::CANCELLED)) {
    FinishDownload(result);
    return;
  }

  // The downloader may ignore the cancellation and fail later with another
  // error. Don't start a new transfer in that case.
  if (is_cancelled_) {
    // The metrics keep the actual error and extra code of the transfer.
    FinishDownload(
        {.error = std::to_underlying(CrxDownloaderError::CANCELLED)});
    return;
  }

  // If an error has occurred, try the next url if there is any,
  // or try the successor in the chain if there is any successor.
  // If this downloader has received a 5xx or 429 error for the current url,
  // as indicated by the `is_handled` flag, remove that url from the list of
  // urls so the url is never tried again down the chain.
  if (is_handled) {
    current_url_ = urls_.erase(current_url_);
  } else {
    ++current_url_;
  }

  // Try downloading from another url from the list.
  if (current_url_ != urls_.end()) {
    StartAttempt(*current_url_);
    return;
  }

  // Try downloading using the next downloader.
  if (successor_ && !urls_.empty()) {
    cancel_attempt_callback_ = successor_->StartDownload(
        urls_, expected_hash_, progress_callback_,
        std::move(download_callback_), expected_size_);
    return;
  }

  // The download ends here since there is no url nor downloader to handle this
  // download request further.
  FinishDownload(result);
}

std::ostream& operator<<(
    std::ostream& os,
    CrxDownloader::DownloadMetrics::Downloader downloader) {
  switch (downloader) {
    case CrxDownloader::DownloadMetrics::kNone:
      return os << "none";
    case CrxDownloader::DownloadMetrics::kUrlFetcher:
      return os << "direct";
    case CrxDownloader::DownloadMetrics::kBits:
      return os << "bits";
    case CrxDownloader::DownloadMetrics::kBackgroundMac:
      return os << "nsurlsession_background";
    case CrxDownloader::DownloadMetrics::kDeliveryOptimization:
      return os << "delivery_optimization";
  }
  return os << "unknown(" << std::to_underlying(downloader) << ")";
}

std::ostream& operator<<(std::ostream& os,
                         const CrxDownloader::DownloadMetrics& metrics) {
  return os << "DownloadMetrics{url=" << metrics.url.spec()
            << ", downloader=" << metrics.downloader
            << ", error=" << metrics.error
            << ", extra_code1=" << metrics.extra_code1
            << ", downloaded_bytes=" << metrics.downloaded_bytes
            << ", total_bytes=" << metrics.total_bytes
            << ", download_time_ms=" << metrics.download_time_ms << "}";
}

}  // namespace update_client
