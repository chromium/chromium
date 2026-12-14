// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/cloud_content_scanning/file_analysis_request_base.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/post_job.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_request.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_service.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/file_opening_job.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/obfuscation/core/download_obfuscator.h"
#include "components/enterprise/obfuscation/core/utils.h"
#include "components/file_access/scoped_file_access.h"
#include "components/file_access/scoped_file_access_delegate.h"
#include "crypto/secure_hash.h"
#include "crypto/sha2.h"
#include "net/base/filename_util.h"
#include "net/base/mime_sniffer.h"
#include "net/base/mime_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/content_uri_utils.h"
#endif

namespace enterprise_connectors {

namespace {

constexpr size_t kReadFileChunkSize = 1024 * 1024;
constexpr size_t kMaxUploadSizeMetricsKB = 500 * 1024;
constexpr uint64_t kMaxHashComputeSizeBytes = 25ull * 1024 * 1024 * 1024;

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
bool IsZipFile(const base::FilePath::StringType& extension,
               const std::string& mime_type) {
  return extension == FILE_PATH_LITERAL(".zip") ||
         mime_type == "application/x-zip-compressed" ||
         mime_type == "application/zip";
}

bool IsRarFile(const base::FilePath::StringType& extension,
               const std::string& mime_type) {
  return extension == FILE_PATH_LITERAL(".rar") ||
         mime_type == "application/vnd.rar" ||
         mime_type == "application/x-rar-compressed";
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Returns the file name to send in the scanning request.
std::string GetRequestFilename(const base::FilePath& path,
                               const base::FilePath& file_name) {
#if BUILDFLAG(IS_ANDROID)
  // A content URI (e.g. "content://authority/document/123") isn't
  // meaningful as a file name, so use the display name provided by the
  // caller instead.
  if (path.IsContentUri() && !file_name.empty()) {
    return file_name.AsUTF8Unsafe();
  }
#endif  // BUILDFLAG(IS_ANDROID)
  return path.AsUTF8Unsafe();
}

std::string GetFileMimeType(const base::FilePath& path,
                            std::string_view first_bytes) {
  std::string sniffed_mime_type;
  bool sniff_found = net::SniffMimeType(
      std::string_view(first_bytes.data(),
                       std::min(first_bytes.size(),
                                static_cast<size_t>(net::kMaxBytesToSniff))),
      net::FilePathToFileURL(path),
      /*type_hint*/ std::string(), net::ForceSniffFileUrlsForHtml::kDisabled,
      &sniffed_mime_type);

  if (sniff_found && !sniffed_mime_type.empty() &&
      sniffed_mime_type != "text/*" &&
      sniffed_mime_type != "application/octet-stream") {
    return sniffed_mime_type;
  }

  // If the file got a trivial or empty mime type sniff, fall back to using its
  // extension if possible.
  base::FilePath::StringType ext = path.FinalExtension();
  if (ext.empty()) {
    return sniffed_mime_type;
  }

  if (ext[0] == FILE_PATH_LITERAL('.')) {
    ext = ext.substr(1);
  }

  std::string ext_mime_type;
  bool ext_found = net::GetMimeTypeFromExtension(ext, &ext_mime_type);

  if (!ext_found || ext_mime_type.empty()) {
    return sniffed_mime_type;
  }

  return ext_mime_type;
}

// Perform hash computation, which can be CPU cycle intensive. Since hash
// computation can occur after RunCallback to unblock the user faster, make it
// the last operation which uses the file and release the associated scoped file
// access at the end of this function.
// Both parameters are moved into this function as this should be the last
// function to use the file, and are released by going out of scope.
// scoped_file_access will not do anything outside of ChromeOS.
std::string ComputeHashBlocking(
    base::File file,
    std::unique_ptr<file_access::ScopedFileAccess> scoped_file_access,
    const std::atomic<bool>* is_cancelled) {
  if (file.Seek(base::File::FROM_BEGIN, 0) != 0) {
    return "";  // return empty string to indicate error.
  }

  std::unique_ptr<crypto::SecureHash> secure_hash =
      crypto::SecureHash::Create(crypto::SecureHash::SHA256);
  size_t bytes_read = 0;
  size_t file_size = file.GetLength();
  std::vector<char> buf(kReadFileChunkSize);
  bool cancel_enabled = base::FeatureList::IsEnabled(
      enterprise_connectors::kEnableCancelUploadOnContentAnalysis);

  // Poll for cancellation once before every chunk read. The previous interval
  // (100 MB) was larger than the max content analysis upload size
  // (`BinaryUploadService::kMaxUploadSizeBytes` /
  // `kMaxContentAnalysisFileSizeMB`), so the check below never ran for
  // realistic files and an in-progress hash could not be preempted at all.
  // Checking once per chunk bounds cancellation latency to a single
  // outstanding read, which matters on platforms where an individual read can
  // block for a long time (AV/EDR filter drivers, network shares, cloud
  // placeholder files that must be hydrated on read). A relaxed atomic load is
  // negligible next to reading and SHA-256 hashing a whole chunk.
  constexpr size_t kCancelCheckIntervalBytes = kReadFileChunkSize;
  size_t next_cancel_check_bytes = kCancelCheckIntervalBytes;

  // Always check once at the very beginning.
  if (cancel_enabled && is_cancelled &&
      is_cancelled->load(std::memory_order_relaxed)) {
    return "";
  }

  while (bytes_read < file_size) {
    if (bytes_read >= next_cancel_check_bytes) {
      if (cancel_enabled && is_cancelled &&
          is_cancelled->load(std::memory_order_relaxed)) {
        return "";  // return empty string to indicate cancelled.
      }
      next_cancel_check_bytes += kCancelCheckIntervalBytes;
    }

    std::optional<size_t> bytes_currently_read =
        file.ReadAtCurrentPos(base::as_writable_byte_span(buf));
    if (!bytes_currently_read.has_value()) {
      return "";  // return empty string to indicate error.
    }

    secure_hash->Update(
        base::as_byte_span(buf).first(bytes_currently_read.value()));
    bytes_read += bytes_currently_read.value();
  }

  std::array<uint8_t, crypto::kSHA256Length> hash;
  secure_hash->Finish(hash);

  return base::HexEncode(hash);
}

bool ShouldCheckVirtualFile(const base::FilePath& path) {
  return FileAnalysisRequestBase::IsVirtualFile(path);
}

std::optional<std::string> DetectFileMimeType(const base::FilePath& path,
                                              base::File& file) {
#if BUILDFLAG(IS_ANDROID)
  if (path.IsContentUri()) {
    std::string content_mime_type = base::GetContentUriMimeType(path);
    if (!content_mime_type.empty()) {
      return content_mime_type;
    }
  }
#endif

  if (ShouldCheckVirtualFile(path)) {
    base::FilePath::StringType ext = path.FinalExtension();
    if (!ext.empty() && ext[0] == FILE_PATH_LITERAL('.')) {
      ext = ext.substr(1);
    }
    std::string mime_type;
    net::GetMimeTypeFromExtension(ext, &mime_type);
    return mime_type;
  }

  std::vector<char> buf(kReadFileChunkSize);
  std::optional<size_t> bytes_currently_read =
      file.ReadAtCurrentPos(base::as_writable_byte_span(buf));
  if (!bytes_currently_read.has_value()) {
    return std::nullopt;
  }

  // Use the first read chunk to get the mimetype as necessary.
  return GetFileMimeType(
      path, std::string_view(buf.data(), bytes_currently_read.value()));
}

std::pair<ScanRequestUploadResult, BinaryUploadRequest::Data>
GetFileDataBlocking(
    const base::FilePath& path,
    std::unique_ptr<file_access::ScopedFileAccess> scoped_file_access,
    bool detect_mime_type,
    bool is_obfuscated,
    bool force_sync_hash_computation,
    std::string precomputed_hash,
    const std::atomic<bool>* is_cancelled,
    base::OnceCallback<std::string()>& output_compute_hash_callback) {
  DCHECK(!path.empty());

  // The returned `Data` must always have a valid `path` member, regardless
  // if this function succeeds or not.  The other members of `Data` may or
  // may not be filled in.
  BinaryUploadRequest::Data file_data;
  file_data.path = path;

  // FLAG_WIN_SHARE_DELETE is necessary to allow the file to be renamed by the
  // user clicking "Open Now" without causing download errors.
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ |
                            base::File::FLAG_WIN_SHARE_DELETE);

  if (!file.IsValid()) {
    return std::make_pair(ScanRequestUploadResult::kUnknown, file_data);
  }

#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/428696170): Scan pipe-backed files instead of failing them
  // by copying the stream into a temporary file (capped at the max upload
  // size) and scanning that copy.
  if (path.IsContentUri() && file.Seek(base::File::FROM_CURRENT, 0) < 0) {
    return std::make_pair(ScanRequestUploadResult::kUnknown, file_data);
  }
#endif  // BUILDFLAG(IS_ANDROID)

  file_data.size = file.GetLength();
  if (file_data.size == 0) {
    return std::make_pair(ScanRequestUploadResult::kSuccess, file_data);
  }
  // Create a histogram to track the size of files being scanned up to 500MB.
  base::UmaHistogramCustomCounts("Enterprise.FileAnalysisRequest.FileSize",
                                 file_data.size / 1024, 1,
                                 kMaxUploadSizeMetricsKB, 50);

  size_t max_file_size_bytes = BinaryUploadService::kMaxUploadSizeBytes;
  if (base::FeatureList::IsEnabled(kEnableNewUploadSizeLimit)) {
    max_file_size_bytes = 1024 * 1024 * kMaxContentAnalysisFileSizeMB.Get();
  }

  if (detect_mime_type) {
    std::optional<std::string> detected_mime_type =
        DetectFileMimeType(path, file);
    if (!detected_mime_type.has_value()) {
      // Reset the size to zero since some code assumes an UNKNOWN result is
      // matched with a zero size.
      file_data.size = 0;
      return {ScanRequestUploadResult::kUnknown, file_data};
    }
    file_data.mime_type = std::move(*detected_mime_type);
  }

  if (ShouldCheckVirtualFile(path) && file_data.size > max_file_size_bytes) {
    file_data.hash = std::move(precomputed_hash);
    return {ScanRequestUploadResult::kFileTooLarge, std::move(file_data)};
  }

  // Since we will be sending the deobfuscated file data in the request, set the
  // size to match.
  if (is_obfuscated) {
    enterprise_obfuscation::DownloadObfuscator obfuscator;
    auto overhead = obfuscator.CalculateDeobfuscationOverhead(file);
    if (overhead.has_value()) {
      file_data.size -= overhead.value();
      file_data.is_obfuscated = true;
    }
  }

  // Reuse a precomputed hash (e.g. from single-file downloads) instead of
  // re-reading and hashing the file from disk. Otherwise, when forced, if the
  // feature is not enabled, or if the file is not large enough, compute the
  // hash synchronously and add to file data.
  if (!precomputed_hash.empty()) {
    file_data.hash = std::move(precomputed_hash);
  } else if (force_sync_hash_computation ||
             !base::FeatureList::IsEnabled(
                 enterprise_connectors::kContentHashInFileUploadFinalCall) ||
             file_data.size <= max_file_size_bytes) {
    file_data.hash = ComputeHashBlocking(
        std::move(file), std::move(scoped_file_access), is_cancelled);
    if (file_data.hash.empty()) {
      // Reset the size to zero since some code assumes an UNKNOWN result is
      // matched with a zero size.
      file_data.size = 0;
      return {
          is_cancelled && is_cancelled->load(std::memory_order_relaxed)
              ? enterprise_connectors::ScanRequestUploadResult::kUserCancelled
              : enterprise_connectors::ScanRequestUploadResult::kUnknown,
          file_data};
    }
  } else if (file_data.size > kMaxHashComputeSizeBytes) {
    // When none of the above conditions are true and the file is very large,
    // avoid excessive compute time by not computing the hash.
    file_data.hash = "";
  } else {
    // Otherwise, set the function parameter reference to a callback that
    // computes the hash.
    output_compute_hash_callback =
        base::BindOnce(&ComputeHashBlocking, std::move(file),
                       std::move(scoped_file_access), is_cancelled);
  }

  return {file_data.size <= max_file_size_bytes
              ? ScanRequestUploadResult::kSuccess
              : ScanRequestUploadResult::kFileTooLarge,
          std::move(file_data)};
}

}  // namespace

FileAnalysisRequestBase::FileAnalysisRequestBase(
    const AnalysisSettings& analysis_settings,
    base::FilePath path,
    base::FilePath file_name,
    std::string mime_type,
    bool delay_opening_file,
    BinaryUploadRequest::ContentAnalysisCallback callback,
    BrowserPolicyConnectorGetter policy_connector_getter,
    scoped_refptr<base::SequencedTaskRunner> ui_task_runner,
    BinaryUploadRequest::RequestStartCallback start_callback,
    bool is_obfuscated,
    bool force_sync_hash_computation)
    : BinaryUploadRequest(std::move(callback),
                          analysis_settings.cloud_or_local_settings,
                          std::move(start_callback),
                          std::move(policy_connector_getter)),
      tag_settings_(analysis_settings.tags),
      path_(std::move(path)),
      file_name_(std::move(file_name)),
      delay_opening_file_(delay_opening_file),
      is_obfuscated_(is_obfuscated),
      force_sync_hash_computation_(force_sync_hash_computation),
      ui_task_runner_(ui_task_runner) {
  CHECK(ui_task_runner_);
  DCHECK(!path_.empty());
  set_filename(GetRequestFilename(path_, file_name_));
  cached_data_.mime_type = std::move(mime_type);
}

FileAnalysisRequestBase::~FileAnalysisRequestBase() {
  // If the object is going to be gone but there are still callbacks waiting for
  // hash, let them know some error occurred.
  if (!hash_notify_callbacks_.empty()) {
    OnGotHash(cached_data_.hash);
  }
}

void FileAnalysisRequestBase::set_file_opening_job(
    scoped_refptr<safe_browsing::FileOpeningJob> file_opening_job) {
  file_opening_job_ = std::move(file_opening_job);
}

void FileAnalysisRequestBase::GetRequestData(DataCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  data_callback_ = std::move(callback);

  if (has_cached_result_) {
    RunCallback();
    return;
  }

  if (!delay_opening_file_) {
    file_access::RequestFilesAccessForSystem(
        {path_}, base::BindOnce(&FileAnalysisRequestBase::GetData,
                                weakptr_factory_.GetWeakPtr()));
  }
}

void FileAnalysisRequestBase::Cancel() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  file_opening_job_.reset();
  data_callback_.Reset();
}

void FileAnalysisRequestBase::OpenFile(const std::atomic<bool>* is_cancelled) {
  DCHECK(!data_callback_.is_null());

  // Opening the file synchronously here is OK since OpenFile should be called
  // on a base::MayBlock() thread.
  base::OnceCallback<std::string()> compute_hash_callback;
  std::pair<enterprise_connectors::ScanRequestUploadResult, Data> file_data =
      GetFileDataBlocking(path_, std::move(scoped_file_access_),
                          cached_data_.mime_type.empty(), is_obfuscated_,
                          force_sync_hash_computation_, precomputed_hash_,
                          is_cancelled, compute_hash_callback);

  if (compute_hash_callback) {
    register_on_got_hash_callback_ = base::BindPostTask(
        ui_task_runner_,
        base::BindRepeating(&FileAnalysisRequestBase::RegisterOnGotHashCallback,
                            weakptr_factory_.GetWeakPtr()));
  }

  // The result of opening the file is passed back to the UI thread since
  // |data_callback_| calls functions that must run there.
  ui_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&FileAnalysisRequestBase::OnGotFileData,
                     weakptr_factory_.GetWeakPtr(), std::move(file_data)));

  if (compute_hash_callback) {
    std::move(compute_hash_callback)
        .Then(base::BindPostTask(
            ui_task_runner_, base::BindOnce(&FileAnalysisRequestBase::OnGotHash,
                                            weakptr_factory_.GetWeakPtr())))
        .Run();
  }
}

void FileAnalysisRequestBase::RegisterOnGotHashCallback(
    bool call_last,
    enterprise_connectors::OnGotHashCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!cached_data_.hash.empty() ||
      (cached_result_ ==
       enterprise_connectors::ScanRequestUploadResult::kUnknown)) {
    std::move(callback).Run(cached_data_.hash);
  } else {
    if (call_last) {
      CHECK(!register_cb_called_last);
      register_cb_called_last = true;
      hash_notify_callbacks_.push_back(std::move(callback));
    } else {
      hash_notify_callbacks_.push_front(std::move(callback));
    }
  }
}

void FileAnalysisRequestBase::OnGotHash(std::string hash) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (hash.empty()) {
    // If the returned hash was empty, an error must have occurred while
    // computing. Reset the size to zero since some code assumes an kUnknown
    // result is matched with a zero size. Registered callbacks should also
    // handle this.
    cached_data_.size = 0;
    cached_result_ = enterprise_connectors::ScanRequestUploadResult::kUnknown;
  }
  cached_data_.hash = hash;
  set_digest(hash);
  while (!hash_notify_callbacks_.empty()) {
    std::move(hash_notify_callbacks_.front()).Run(hash);
    hash_notify_callbacks_.pop_front();
  }
  file_opening_job_.reset();
}

bool FileAnalysisRequestBase::HasMalwareRequest() const {
  for (const std::string& tag : content_analysis_request().tags()) {
    if (tag == kMalwareTag) {
      return true;
    }
  }
  return false;
}

void FileAnalysisRequestBase::OnGotFileData(
    std::pair<ScanRequestUploadResult, Data> result_and_data) {
  DCHECK(!result_and_data.second.path.empty());
  DCHECK_EQ(result_and_data.second.path, path_);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  scoped_file_access_.reset();
  if (!register_on_got_hash_callback_) {
    file_opening_job_.reset();
  }
  if (result_and_data.first != ScanRequestUploadResult::kSuccess) {
    CacheResultAndData(result_and_data.first,
                       std::move(result_and_data.second));
    RunCallback();
    return;
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  CacheResultAndData(enterprise_connectors::ScanRequestUploadResult::kSuccess,
                     std::move(result_and_data.second));
  RunCallback();
#else
  const std::string& mime_type = cached_data_.mime_type.empty()
                                     ? result_and_data.second.mime_type
                                     : cached_data_.mime_type;
  base::FilePath::StringType ext(file_name_.FinalExtension());
  std::ranges::transform(ext, ext.begin(), tolower);

  if (IsZipFile(ext, mime_type)) {
    ProcessZipFile(std::move(result_and_data.second));
  } else if (IsRarFile(ext, mime_type)) {
    ProcessRarFile(std::move(result_and_data.second));
  } else {
    CacheResultAndData(ScanRequestUploadResult::kSuccess,
                       std::move(result_and_data.second));
    RunCallback();
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
}

void FileAnalysisRequestBase::CacheResultAndData(ScanRequestUploadResult result,
                                                 Data data) {
  has_cached_result_ = true;
  cached_result_ = result;

  // If the mime type is already set, it shouldn't be overwritten.
  if (!cached_data_.mime_type.empty()) {
    data.mime_type = std::move(cached_data_.mime_type);
  }

  DCHECK(!data.path.empty());
  cached_data_ = std::move(data);

  set_file_size(cached_data_.size);
  set_digest(cached_data_.hash);
  set_content_type(cached_data_.mime_type);
}

void FileAnalysisRequestBase::RunCallback() {
  if (!data_callback_.is_null()) {
    std::move(data_callback_).Run(cached_result_, cached_data_);
  }
}

void FileAnalysisRequestBase::GetData(
    file_access::ScopedFileAccess file_access) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  scoped_file_access_ =
      std::make_unique<file_access::ScopedFileAccess>(std::move(file_access));
  base::OnceCallback<std::string()> unused_hash_callback;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE, base::MayBlock()},
      base::BindOnce(&GetFileDataBlocking, path_,
                     std::move(scoped_file_access_),
                     cached_data_.mime_type.empty(), is_obfuscated_,
                     force_sync_hash_computation_,
                     !precomputed_hash_.empty() ? precomputed_hash_ : digest(),
                     nullptr, base::OwnedRef(std::move(unused_hash_callback))),
      base::BindOnce(&FileAnalysisRequestBase::OnGotFileData,
                     weakptr_factory_.GetWeakPtr()));
}

namespace {
bool g_is_virtual_file_for_testing = false;
}  // namespace

// static
void FileAnalysisRequestBase::SetIsVirtualFileForTesting(bool is_virtual) {
  g_is_virtual_file_for_testing = is_virtual;
}

// static
bool FileAnalysisRequestBase::IsVirtualFile(const base::FilePath& path) {
  if (g_is_virtual_file_for_testing) {
    return true;
  }
#if BUILDFLAG(IS_CHROMEOS)
  return base::FilePath("/media/fuse").IsParent(path);
#else
  return false;
#endif
}

}  // namespace enterprise_connectors
