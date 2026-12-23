// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/url_fetcher_downloader.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/clamped_math.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/optional_util.h"
#include "build/build_config.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/network.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/update_client_metrics.h"
#include "components/update_client/utils.h"
#include "url/gurl.h"

namespace update_client {

BASE_FEATURE(kUrlFetcherPartialDownloadResume,
             base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

// Deletes `entry` without following symbolic links.
void DeletePartialCacheEntry(const base::FilePath& entry) {
  if (base::IsLink(entry)) {
    base::DeleteFile(entry);
    return;
  }
  RetryFileOperation(&base::DeletePathRecursively, entry);
}

// Removes non-payload entries directly under `hash_dir`.
void PruneStrayEntries(const base::FilePath& hash_dir) {
  constexpr int kEntryEnumTypes = base::FileEnumerator::FILES |
                                  base::FileEnumerator::DIRECTORIES
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
                                  | base::FileEnumerator::SHOW_SYM_LINKS
#endif
      ;
  base::FileEnumerator entry_enum(hash_dir, /*recursive=*/false,
                                  kEntryEnumTypes);
  for (base::FilePath entry = entry_enum.Next(); !entry.empty();
       entry = entry_enum.Next()) {
    if (entry.BaseName() != base::FilePath(kPartialPayloadFileName)) {
      DeletePartialCacheEntry(entry);
    }
  }
}

// Returns the reusable byte count for `file_path`, deleting invalid or expired
// entries. Returns `std::nullopt` if deleting an invalid or expired entry
// fails.
std::optional<int64_t> InspectPartialPayload(const base::FilePath& file_path) {
  if (base::IsLink(file_path)) {
    return base::DeleteFile(file_path) ? std::optional<int64_t>(0)
                                       : std::nullopt;
  }
  base::File::Info info;
  if (!base::GetFileInfo(file_path, &info)) {
    return 0;
  }
  if (!info.is_directory && info.size > 0 &&
      (base::Time::Now() - info.last_modified) <= kPartialDownloadTtl) {
    return info.size;
  }
  const bool deleted =
      info.is_directory
          ? RetryFileOperation(&base::DeletePathRecursively, file_path)
          : RetryFileOperation(&base::DeleteFile, file_path);
  return deleted ? std::optional<int64_t>(0) : std::nullopt;
}

// Builds the blocking cleanup task for `CancelMode::kDeletePartialDownload`,
// purging both any temp directory and cached partial downloads for `app_id`.
// `download_cache_root` may be null.
base::OnceClosure BuildDeleteCancelCleanupTask(
    bool use_partial_cache,
    const base::FilePath& download_dir,
    const base::FilePath* download_cache_root,
    const std::string& app_id) {
  const bool delete_temp_dir = !use_partial_cache && !download_dir.empty();
  const bool purge_partial_cache =
      download_cache_root && !download_cache_root->empty() && !app_id.empty();
  if (!delete_temp_dir && !purge_partial_cache) {
    return base::OnceClosure();
  }
  return base::BindOnce(
      [](bool delete_temp_dir, const base::FilePath& download_dir,
         const base::FilePath& cache_root, const std::string& app_id) {
        if (delete_temp_dir) {
          RetryFileOperation(&base::DeletePathRecursively, download_dir);
        }
        if (!cache_root.empty() && !app_id.empty()) {
          PurgePartialDownloads(cache_root, app_id);
        }
      },
      delete_temp_dir, download_dir,
      purge_partial_cache ? *download_cache_root : base::FilePath(), app_id);
}

// Builds the blocking cleanup task for a failed or cancelled download attempt.
// `download_cache_root` may be null; it must be non-null when
// `use_partial_cache && fetch_result.is_disk_full` is true.
base::OnceClosure BuildErrorCleanupTask(
    bool use_partial_cache,
    const base::FilePath& download_dir,
    const base::FilePath& file_path,
    const base::FilePath* download_cache_root,
    const std::string& app_id,
    std::optional<CancelMode> cancel_mode,
    const NetworkFetcher::ResumableDownloadResult& fetch_result) {
  if (cancel_mode == CancelMode::kDeletePartialDownload) {
    return BuildDeleteCancelCleanupTask(use_partial_cache, download_dir,
                                        download_cache_root, app_id);
  }
  if (use_partial_cache && fetch_result.is_disk_full) {
    return base::BindOnce(&PurgePartialDownloads, *download_cache_root, app_id);
  }
  if (download_dir.empty()) {
    return base::OnceClosure();
  }
  if (!use_partial_cache) {
    return base::BindOnce(
        [](const base::FilePath& download_dir) {
          RetryFileOperation(&base::DeletePathRecursively, download_dir);
        },
        download_dir);
  }
  if (fetch_result.invalidate_partial_file) {
    return base::BindOnce(
        [](const base::FilePath& file_path, const base::FilePath& app_dir) {
          DeleteFileAndEmptyParentDirectory(file_path);
          DeleteEmptyDirectory(app_dir);
        },
        file_path, download_dir.DirName());
  }
  // Preserve partial payload for resumption; prune only empty dirs.
  return base::BindOnce(
      [](const base::FilePath& download_dir) {
        DeleteEmptyDirectory(download_dir);
        DeleteEmptyDirectory(download_dir.DirName());
      },
      download_dir);
}

// Classifies the partial-cache resume outcome for a completed download attempt,
// or returns `std::nullopt` when partial caching is inactive or an error keeps
// the partial prefix.
std::optional<metrics::UrlFetcherResumeOutcome> ClassifyResumeOutcome(
    bool use_partial_cache,
    int64_t initial_resumed_bytes,
    int response_code,
    bool is_matching_416,
    int error,
    std::optional<CancelMode> cancel_mode,
    const NetworkFetcher::ResumableDownloadResult& fetch_result) {
  if (!use_partial_cache) {
    return std::nullopt;
  }
  if (error != 0) {
    if (cancel_mode == CancelMode::kDeletePartialDownload ||
        fetch_result.is_disk_full) {
      return metrics::UrlFetcherResumeOutcome::kCachePurged;
    }
    if (fetch_result.invalidate_partial_file) {
      return response_code == 416 && initial_resumed_bytes > 0
                 ? metrics::UrlFetcherResumeOutcome::kRangeMismatch416
                 : metrics::UrlFetcherResumeOutcome::kCachePurged;
    }
    return std::nullopt;
  }
  if (is_matching_416) {
    return metrics::UrlFetcherResumeOutcome::kAlreadyComplete416;
  }
  if (response_code == 206 && initial_resumed_bytes > 0) {
    return metrics::UrlFetcherResumeOutcome::kResumed206;
  }
  if (response_code == 200) {
    return initial_resumed_bytes > 0
               ? metrics::UrlFetcherResumeOutcome::kRestarted200
               : metrics::UrlFetcherResumeOutcome::kFreshDownload;
  }
  return std::nullopt;
}

}  // namespace

struct UrlFetcherDownloader::DownloadDirSetup {
  base::FilePath download_dir;
  base::FilePath file_path;
  int64_t resumed_bytes = 0;
  bool use_partial_cache = false;
};

struct UrlFetcherDownloader::DownloadOutcome {
  bool is_handled = false;
  bool is_matching_416 = false;
  Result result;
  DownloadMetrics download_metrics;
};

// static
UrlFetcherDownloader::DownloadDirSetup UrlFetcherDownloader::PrepareDownloadDir(
    const base::FilePath::StringType& prod_id,
    const std::string& app_id,
    const std::string& expected_hash,
    const std::string& url_filename,
    std::optional<base::FilePath> download_cache_root,
    bool use_partial_cache) {
  auto make_temp_setup = [&]() {
    DownloadDirSetup setup;
    CreateTempDirectory(
        base::StrCat({prod_id, FILE_PATH_LITERAL("_chrome_url_fetcher_")}),
        &setup.download_dir);
    if (!setup.download_dir.empty()) {
      setup.file_path = setup.download_dir.AppendUTF8(url_filename);
    }
    return setup;
  };

  if (!use_partial_cache || !download_cache_root) {
    return make_temp_setup();
  }

  const base::FilePath partial_root =
      download_cache_root->AppendUTF8(kUrlFetcherPartialDir);
  const base::FilePath app_dir =
      GetPartialDownloadAppDir(*download_cache_root, app_id);
  const base::FilePath hash_dir =
      GetPartialDownloadDir(*download_cache_root, app_id, expected_hash);
  if (hash_dir.empty() || base::IsLink(partial_root) || base::IsLink(app_dir) ||
      base::IsLink(hash_dir) || !base::CreateDirectory(hash_dir) ||
      base::IsLink(partial_root) || base::IsLink(app_dir) ||
      base::IsLink(hash_dir)) {
    return make_temp_setup();
  }

  PruneStrayEntries(hash_dir);
  const base::FilePath file_path = hash_dir.Append(kPartialPayloadFileName);
  const std::optional<int64_t> resumed_bytes = InspectPartialPayload(file_path);
  if (!resumed_bytes) {
    return make_temp_setup();
  }
  return {
      .download_dir = hash_dir,
      .file_path = file_path,
      .resumed_bytes = *resumed_bytes,
      .use_partial_cache = true,
  };
}

UrlFetcherDownloader::UrlFetcherDownloader(
    scoped_refptr<CrxDownloader> successor,
    scoped_refptr<NetworkFetcherFactory> network_fetcher_factory,
    const std::string& app_id,
    const std::string& prod_id,
    std::optional<base::FilePath> download_cache_root)
    : CrxDownloader(std::move(successor)),
      network_fetcher_factory_(std::move(network_fetcher_factory)),
      app_id_(app_id),
      prod_id_(update_client::UTF8ToStringType(prod_id)),
      download_cache_root_(std::move(download_cache_root)) {}

UrlFetcherDownloader::~UrlFetcherDownloader() = default;

CancelCallback UrlFetcherDownloader::DoStartDownload(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cancel_callback_.Reset();
  cancel_mode_.reset();
  network_fetcher_created_ = false;
  response_code_ = -1;
  initial_resumed_bytes_ = 0;
  resumed_bytes_ = 0;
  total_bytes_ = -1;
  downloaded_bytes_ = -1;
  download_dir_.clear();
  file_path_.clear();
  use_partial_cache_ =
      download_cache_root_.has_value() &&
      !GetPartialDownloadDir(*download_cache_root_, app_id_, expected_hash())
           .empty() &&
      base::FeatureList::IsEnabled(kUrlFetcherPartialDownloadResume);

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTaskTraits,
      base::BindOnce(&UrlFetcherDownloader::PrepareDownloadDir, prod_id_,
                     app_id_, expected_hash(), url.ExtractFileName(),
                     download_cache_root_, use_partial_cache_),
      base::BindOnce(&UrlFetcherDownloader::StartUrlFetch, this, url));
  return base::BindOnce(&UrlFetcherDownloader::Cancel, this);
}

void UrlFetcherDownloader::StartUrlFetch(const GURL& url,
                                         DownloadDirSetup setup) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  download_start_time_ = base::TimeTicks::Now();
  download_dir_ = std::move(setup.download_dir);
  file_path_ = std::move(setup.file_path);
  initial_resumed_bytes_ = setup.resumed_bytes;
  resumed_bytes_ = setup.resumed_bytes;
  use_partial_cache_ = setup.use_partial_cache;

  if (cancel_mode_ || download_dir_.empty()) {
    // Nothing to fetch: report through the completion path, which derives the
    // error from the state rather than from these arguments.
    FinalizeDownload({.net_error = -1, .content_size = -1});
    return;
  }

  network_fetcher_ = network_fetcher_factory_->Create();
  if (!network_fetcher_) {
    // The completion path reports this as NO_NETWORK_FETCHER.
    FinalizeDownload({.net_error = -1, .content_size = -1});
    return;
  }
  network_fetcher_created_ = true;
  base::OnceClosure cancel_callback =
      use_partial_cache_
          ? network_fetcher_->DownloadToFileResumable(
                url, file_path_, resumed_bytes_,
                base::BindRepeating(&UrlFetcherDownloader::OnResponseStarted,
                                    this),
                base::BindRepeating(&UrlFetcherDownloader::OnDownloadProgress,
                                    this),
                base::BindOnce(
                    &UrlFetcherDownloader::OnResumableDownloadComplete, this))
          : network_fetcher_->DownloadToFile(
                url, file_path_,
                base::BindRepeating(&UrlFetcherDownloader::OnResponseStarted,
                                    this),
                base::BindRepeating(&UrlFetcherDownloader::OnDownloadProgress,
                                    this),
                base::BindOnce(&UrlFetcherDownloader::OnNetworkFetcherComplete,
                               this));
  if (network_fetcher_) {
    cancel_callback_ = std::move(cancel_callback);
  }
}

void UrlFetcherDownloader::Cancel(CancelMode mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cancel_mode_) {
    return;
  }
  cancel_mode_ = mode;
  // If the fetch is in flight, the network fetcher reports its completion, and
  // the completion path reports the cancellation. Otherwise `StartUrlFetch()`
  // does.
  if (cancel_callback_) {
    std::move(cancel_callback_).Run();
  }
}

void UrlFetcherDownloader::OnNetworkFetcherComplete(int net_error,
                                                    int64_t content_size) {
  OnResumableDownloadComplete(
      {.net_error = net_error, .content_size = content_size});
}

void UrlFetcherDownloader::OnResumableDownloadComplete(
    NetworkFetcher::ResumableDownloadResult fetch_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cancel_callback_.Reset();
  if (network_fetcher_) {
    main_task_runner()->DeleteSoon(FROM_HERE, std::move(network_fetcher_));
  }
  FinalizeDownload(std::move(fetch_result));
}

UrlFetcherDownloader::DownloadOutcome UrlFetcherDownloader::ComputeOutcome(
    const NetworkFetcher::ResumableDownloadResult& fetch_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool is_matching_416 = !fetch_result.net_error && use_partial_cache_ &&
                               response_code_ == 416 && resumed_bytes_ > 0 &&
                               !fetch_result.invalidate_partial_file;
  if (!cancel_mode_ && is_matching_416) {
    total_bytes_ = resumed_bytes_;
  }

  // Consider a 5xx response from the server as an indication to terminate
  // the request and avoid overloading the server in this case.
  int error = -1;
  int extra_code1 = 0;
  if (cancel_mode_) {
    error = std::to_underlying(CrxDownloaderError::CANCELLED);
  } else if (download_dir_.empty()) {
    error = std::to_underlying(CrxDownloaderError::NO_DOWNLOAD_DIR);
  } else if (!network_fetcher_created_) {
    error = std::to_underlying(CrxDownloaderError::NO_NETWORK_FETCHER);
  } else if (is_matching_416 ||
             (!fetch_result.net_error &&
              (response_code_ == 200 ||
               (use_partial_cache_ && response_code_ == 206)))) {
    error = 0;
  } else if (response_code_ != -1) {
    error = response_code_;
    extra_code1 = fetch_result.net_error;
  } else {
    error = fetch_result.net_error;
  }

  // A cancelled download is handled: CrxDownloader does not retry it.
  const bool is_handled =
      error == 0 || IsHttpServerError(error) || cancel_mode_.has_value();

  Result result = {.error = error, .extra_code1 = extra_code1};
  if (!error) {
    result.response = file_path_;
  }

  if (use_partial_cache_ && fetch_result.content_size > 0) {
    downloaded_bytes_ = std::max(downloaded_bytes_, fetch_result.content_size);
  }
  // A failed download reports -1, except a cancelled one, which reports the
  // bytes received in the current attempt.
  const int64_t reported_downloaded =
      error ? (cancel_mode_ ? downloaded_bytes_ : -1)
            : (is_matching_416 ? 0 : fetch_result.content_size);
  return {.is_handled = is_handled,
          .is_matching_416 = is_matching_416,
          .result = std::move(result),
          .download_metrics = {.url = url(),
                               .downloader = DownloadMetrics::kUrlFetcher,
                               .error = error,
                               .extra_code1 = extra_code1,
                               .downloaded_bytes = reported_downloaded,
                               .total_bytes = total_bytes_,
                               .download_time_ms = ElapsedMillisecondsSince(
                                   download_start_time_)}};
}

// Single completion path for every outcome: success, a network or HTTP error, a
// missing download directory or network fetcher, or a cancellation.
void UrlFetcherDownloader::FinalizeDownload(
    NetworkFetcher::ResumableDownloadResult fetch_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  DownloadOutcome outcome = ComputeOutcome(fetch_result);
  VLOG(1) << (outcome.result.error ? "Download failed: "
                                   : "Download succeeded: ")
          << outcome.download_metrics << ", file: " << outcome.result.response;

  const bool purged_for_delete_cancel =
      cancel_mode_ == CancelMode::kDeletePartialDownload;
  const std::optional<metrics::UrlFetcherResumeOutcome> resume_outcome =
      ClassifyResumeOutcome(use_partial_cache_, initial_resumed_bytes_,
                            response_code_, outcome.is_matching_416,
                            outcome.result.error, cancel_mode_, fetch_result);
  base::OnceClosure complete_download = base::BindOnce(
      &UrlFetcherDownloader::CompleteDownload, this, outcome.is_handled,
      std::move(outcome.result), std::move(outcome.download_metrics),
      resume_outcome, purged_for_delete_cancel);

  // Sequence error/cancellation cleanup before notifying completion so retries
  // or fallbacks cannot race against directory or partial-file deletion.
  if (outcome.result.error) {
    if (base::OnceClosure cleanup_task =
            BuildErrorCleanupTask(use_partial_cache_, download_dir_, file_path_,
                                  base::OptionalToPtr(download_cache_root_),
                                  app_id_, cancel_mode_, fetch_result)) {
      base::ThreadPool::PostTaskAndReply(FROM_HERE, kTaskTraits,
                                         std::move(cleanup_task),
                                         std::move(complete_download));
      return;
    }
  }

  main_task_runner()->PostTask(FROM_HERE, std::move(complete_download));
}

void UrlFetcherDownloader::CompleteDownload(
    bool is_handled,
    Result result,
    DownloadMetrics download_metrics,
    std::optional<metrics::UrlFetcherResumeOutcome> resume_outcome,
    bool purged_for_delete_cancel) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cancel_mode_ == CancelMode::kDeletePartialDownload &&
      !purged_for_delete_cancel) {
    if (!result.error) {
      result.response.clear();
      result.error = std::to_underlying(CrxDownloaderError::CANCELLED);
      result.extra_code1 = 0;
      download_metrics.error = result.error;
      download_metrics.extra_code1 = 0;
      is_handled = true;
    }
    if (use_partial_cache_) {
      resume_outcome = metrics::UrlFetcherResumeOutcome::kCachePurged;
    }
    if (base::OnceClosure cleanup_task = BuildDeleteCancelCleanupTask(
            use_partial_cache_, download_dir_,
            base::OptionalToPtr(download_cache_root_), app_id_)) {
      base::ThreadPool::PostTaskAndReply(
          FROM_HERE, kTaskTraits, std::move(cleanup_task),
          base::BindOnce(&UrlFetcherDownloader::CompleteDownload, this,
                         is_handled, std::move(result),
                         std::move(download_metrics), resume_outcome,
                         /*purged_for_delete_cancel=*/true));
      return;
    }
  }
  if (resume_outcome) {
    metrics::RecordUrlFetcherResumeOutcome(*resume_outcome);
    if (*resume_outcome == metrics::UrlFetcherResumeOutcome::kResumed206 ||
        *resume_outcome ==
            metrics::UrlFetcherResumeOutcome::kAlreadyComplete416) {
      metrics::RecordUrlFetcherResumedBytes(initial_resumed_bytes_);
    }
  }
  OnDownloadComplete(is_handled, result, download_metrics);
}

// This callback is used to indicate that a download has been started.
void UrlFetcherDownloader::OnResponseStarted(int response_code,
                                             int64_t content_length) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  VLOG(1) << "url fetcher response started for: " << url().spec();

  response_code_ = response_code;
  if (use_partial_cache_ && response_code == 206) {
    total_bytes_ = content_length >= 0
                       ? int64_t{base::ClampAdd(resumed_bytes_, content_length)}
                       : -1;
    return;
  }
  if (response_code == 200) {
    resumed_bytes_ = 0;
  }
  total_bytes_ = content_length;
}

void UrlFetcherDownloader::OnDownloadProgress(int64_t current) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  downloaded_bytes_ = current;
  CrxDownloader::OnDownloadProgress(
      current >= 0 ? int64_t{base::ClampAdd(resumed_bytes_, current)} : -1,
      total_bytes_);
}

}  // namespace update_client
