// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/crx_cache.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/sequence_checker.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_bound.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "crypto/hash.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace update_client {

namespace {

constexpr base::FilePath::CharType kMetadataFileName[] =
    FILE_PATH_LITERAL("metadata.json");
constexpr std::string_view kMetadataFileNameUtf8 = "metadata.json";

// Deletes `file` and its parent directory if empty. Skips empty or relative
// paths (which could resolve against the working directory), paths containing
// `..` (which could escape the intended directory), and paths ending with a
// separator or naming an existing directory (which are not files, so deleting
// them could remove directories the caller did not mean to touch).
void DeleteExternalFile(const base::FilePath& file) {
  if (!file.IsAbsolute() || file.ReferencesParent() ||
      file.EndsWithSeparator() || base::DirectoryExists(file)) {
    return;
  }
  if (!DeleteFileAndEmptyParentDirectory(file)) {
    PLOG(ERROR) << "Error deleting file or parent directory: " << file;
  }
}

}  // namespace

// Intended to be used in a base::SequenceBound: functions may block.
class CrxCacheSynchronous {
 public:
  virtual ~CrxCacheSynchronous() = default;
  virtual std::multimap<std::string, std::string> ListHashesByAppId() const = 0;
  virtual base::expected<base::FilePath, UnpackerError> GetByHash(
      const std::string& hash) const = 0;
  virtual base::expected<base::FilePath, UnpackerError> Put(
      const base::FilePath& file,
      const std::string& app_id,
      const std::string& hash) = 0;
  virtual void RemoveAll(const std::string& app_id) = 0;
  virtual void Discard(const base::FilePath& file) = 0;
  virtual void RemoveIfNot(const std::vector<std::string>& app_ids) = 0;
};

// CrxCacheImpl uses a metadata.json file of the following format:
// {
//   "hashes": {
//     "hash1": {"appid": "appid1"},
//     "hash2": {"appid": "appid1"},
//      ...
//   }
// }
// and stores files at:
//   cache_root/hash1
//   cache_root/hash2
//   ...
class CrxCacheImpl : public CrxCacheSynchronous {
 public:
  CrxCacheImpl(const CrxCacheImpl&) = delete;
  CrxCacheImpl& operator=(const CrxCacheImpl&) = delete;

  explicit CrxCacheImpl(const base::FilePath& cache_root);

  // Overrides for CrxCacheSynchronous:
  std::multimap<std::string, std::string> ListHashesByAppId() const override;
  base::expected<base::FilePath, UnpackerError> GetByHash(
      const std::string& hash) const override;
  base::expected<base::FilePath, UnpackerError> Put(
      const base::FilePath& file,
      const std::string& app_id,
      const std::string& hash) override;
  void RemoveAll(const std::string& app_id) override;
  void Discard(const base::FilePath& file) override;
  void RemoveIfNot(const std::vector<std::string>& app_ids) override;

 private:
  bool RemoveAllInternal(const std::string& app_id);
  void Remove(const std::string& hash);
  void PersistMetadata();

  SEQUENCE_CHECKER(sequence_checker_);
  const base::FilePath cache_root_;
  base::ImportantFileWriter metadata_writer_;
  base::DictValue metadata_;
};

CrxCacheImpl::CrxCacheImpl(const base::FilePath& cache_root)
    : cache_root_(cache_root),
      metadata_writer_(cache_root_.Append(kMetadataFileName),
                       base::ImportantFileWriter::kBlockCurrentSequence) {
  base::CreateDirectory(cache_root_);
  const base::FilePath metadata_path = metadata_writer_.path();
  base::ImportantFileWriter::RestoreMissingFileIfNeeded(metadata_path);

  bool dirty = false;
  std::string json;
  if (base::ReadFileToString(metadata_path, &json)) {
    if (std::optional<base::DictValue> parsed =
            base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC)) {
      metadata_ = std::move(*parsed);
    } else {
      VLOG(1) << "Failed to parse CrxCache metadata: " << metadata_path;
      dirty = true;
    }
    if (!metadata_.FindDict("hashes")) {
      metadata_.Set("hashes", base::DictValue());
      dirty = true;
    }
  } else {
    metadata_.Set("hashes", base::DictValue());
  }

  base::DictValue* hashes_dict = metadata_.FindDict("hashes");
  CHECK(hashes_dict);

  absl::flat_hash_set<std::string> expected_hashes;
  absl::flat_hash_set<std::string> found_hashes;
  for (const auto [hash, value] : *hashes_dict) {
    expected_hashes.insert(hash);
  }

  // Remove files that are missing metadata entries.
  base::FileEnumerator(cache_root_, false, base::FileEnumerator::FILES)
      .ForEach(
          [&expected_hashes, &found_hashes](const base::FilePath& file_path) {
            const std::string basename = file_path.BaseName().AsUTF8Unsafe();
            if (basename == kMetadataFileNameUtf8) {
              return;
            }
            if (!expected_hashes.contains(basename)) {
              RetryFileOperation(&base::DeleteFile, file_path);
            } else {
              found_hashes.insert(basename);
            }
          });

  // Remove metadata entries that are missing files.
  for (const auto& hash : expected_hashes) {
    if (!found_hashes.contains(hash)) {
      hashes_dict->Remove(hash);
      dirty = true;
    }
  }

  if (dirty) {
    PersistMetadata();
  }
}

std::multimap<std::string, std::string> CrxCacheImpl::ListHashesByAppId()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::multimap<std::string, std::string> hashes;
  const base::DictValue* hashes_dict = metadata_.FindDict("hashes");
  if (!hashes_dict) {
    return hashes;
  }
  for (const auto [hash, value] : *hashes_dict) {
    if (value.is_dict()) {
      const std::string* item_appid = value.GetDict().FindString("appid");
      if (item_appid) {
        hashes.insert({*item_appid, hash});
      }
    }
  }
  return hashes;
}

base::expected<base::FilePath, UnpackerError> CrxCacheImpl::GetByHash(
    const std::string& hash) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::DictValue* hashes_dict = metadata_.FindDict("hashes");
  if (!hashes_dict) {
    return base::unexpected(UnpackerError::kCrxCacheMetadataCorrupted);
  }
  if (!hashes_dict->contains(hash)) {
    return base::unexpected(UnpackerError::kCrxCacheFileNotCached);
  }
  return cache_root_.AppendUTF8(hash);
}

base::expected<base::FilePath, UnpackerError> CrxCacheImpl::Put(
    const base::FilePath& file,
    const std::string& app_id,
    const std::string& hash) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::FilePath dest = cache_root_.AppendUTF8(hash);
  if (file == dest) {
    return dest;  // Already cached.
  }

  bool dirty = RemoveAllInternal(app_id);
  absl::Cleanup persist_if_dirty = [this, &dirty] {
    if (dirty) {
      PersistMetadata();
    }
  };
  if (!base::CreateDirectory(cache_root_)) {
    return base::unexpected(UnpackerError::kFailedToCreateCacheDir);
  }
  if (!base::Move(file, dest)) {
    return base::unexpected(UnpackerError::kFailedToAddToCache);
  }
  LOG_IF(ERROR, !base::IsDirectoryEmpty(file.DirName()))
      << "Unexpected, directory not empty: " << file.DirName();
  if (!DeleteEmptyDirectory(file.DirName())) {
    PLOG(ERROR) << "Error deleting directory: " << file.DirName();
  }

  // Update metadata.
  base::DictValue data;
  data.Set("appid", app_id);
  metadata_.EnsureDict("hashes")->Set(hash, std::move(data));
  dirty = true;
  return dest;
}

void CrxCacheImpl::RemoveAll(const std::string& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (RemoveAllInternal(app_id)) {
    PersistMetadata();
  }
}

bool CrxCacheImpl::RemoveAllInternal(const std::string& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  absl::flat_hash_set<std::string> eviction_hashes;
  const base::DictValue* hashes_dict = metadata_.FindDict("hashes");
  if (!hashes_dict) {
    return false;
  }
  for (const auto [hash, value] : *hashes_dict) {
    if (value.is_dict()) {
      const std::string* item_app_id = value.GetDict().FindString("appid");
      if (item_app_id && app_id == *item_app_id) {
        eviction_hashes.insert(hash);
      }
    }
  }
  for (const auto& hash : eviction_hashes) {
    Remove(hash);
  }
  return !eviction_hashes.empty();
}

void CrxCacheImpl::Discard(const base::FilePath& file) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!file.IsAbsolute() || file.ReferencesParent() ||
      file.EndsWithSeparator()) {
    return;
  }
  if (file.DirName().StripTrailingSeparators() ==
      cache_root_.StripTrailingSeparators()) {
    const std::string hash = file.BaseName().AsUTF8Unsafe();
    const bool is_valid_hash =
        hash.size() == crypto::hash::kSha256Size * 2 &&
        std::ranges::all_of(hash, base::IsHexDigit<char>);
    const base::DictValue* hashes_dict = metadata_.FindDict("hashes");
    if (is_valid_hash && hashes_dict && hashes_dict->contains(hash)) {
      if (!VerifyFileHash256(file, hash)) {
        Remove(hash);
        PersistMetadata();
      }
    }
    return;
  }
  if (file.StripTrailingSeparators() == cache_root_.StripTrailingSeparators() ||
      cache_root_.IsParent(file)) {
    return;
  }
  DeleteExternalFile(file);
}

void CrxCacheImpl::RemoveIfNot(const std::vector<std::string>& app_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  absl::flat_hash_set<std::string> retained_ids(app_ids.begin(), app_ids.end());
  bool removed = false;
  for (const auto& [id, hash] : ListHashesByAppId()) {
    if (!retained_ids.contains(id)) {
      removed |= RemoveAllInternal(id);
    }
  }
  if (removed) {
    PersistMetadata();
  }
}

void CrxCacheImpl::Remove(const std::string& hash) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  RetryFileOperation(&base::DeleteFile, cache_root_.AppendUTF8(hash));
  if (base::DictValue* hashes_dict = metadata_.FindDict("hashes")) {
    hashes_dict->Remove(hash);
  }
}

void CrxCacheImpl::PersistMetadata() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<std::string> json = base::WriteJson(metadata_);
  if (!json) {
    LOG(ERROR) << "Failed to serialize CrxCache metadata.";
    return;
  }
  metadata_writer_.WriteNow(std::move(*json));
}

// `CrxCacheError` implements `CrxCacheSynchronous` when no cache directory is
// provided. `GetByHash()` and `Put()` return errors, while `Discard()` still
// deletes external files.
class CrxCacheError : public CrxCacheSynchronous {
 public:
  CrxCacheError(const CrxCacheError&) = delete;
  CrxCacheError& operator=(const CrxCacheError&) = delete;

  CrxCacheError() = default;

  // Overrides for CrxCache:
  std::multimap<std::string, std::string> ListHashesByAppId() const override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return {};
  }
  base::expected<base::FilePath, UnpackerError> GetByHash(
      const std::string& hash) const override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return base::unexpected(UnpackerError::kCrxCacheNotProvided);
  }
  base::expected<base::FilePath, UnpackerError> Put(
      const base::FilePath& file,
      const std::string& app_id,
      const std::string& hash) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return base::unexpected(UnpackerError::kCrxCacheNotProvided);
  }
  void RemoveAll(const std::string& app_id) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  }
  void Discard(const base::FilePath& file) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    DeleteExternalFile(file);
  }
  void RemoveIfNot(const std::vector<std::string>& app_ids) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  }

 private:
  SEQUENCE_CHECKER(sequence_checker_);
};

CrxCache::CrxCache(std::optional<base::FilePath> path) {
  // Use the default `SKIP_ON_SHUTDOWN` behavior because Chrome destroys
  // `CrxCache` in `PostDestroyThreads()` after `ThreadPoolInstance::Shutdown()`
  // (where posting a `BLOCK_SHUTDOWN` destruction task would DCHECK). Each
  // mutation writes `metadata.json` atomically on this sequence before invoking
  // its callback, and callers that need queued operations to drain before
  // releasing an external lock call `Flush()`.
  auto task_runner = base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE});
  if (path) {
    delegate_ =
        base::SequenceBound<CrxCacheImpl>(std::move(task_runner), *path);
  } else {
    delegate_ = base::SequenceBound<CrxCacheError>(std::move(task_runner));
  }
}

CrxCache::~CrxCache() = default;

void CrxCache::ListHashesByAppId(
    base::OnceCallback<void(const std::multimap<std::string, std::string>&)>
        callback) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_.AsyncCall(&CrxCacheSynchronous::ListHashesByAppId)
      .Then(std::move(callback));
}

void CrxCache::GetByHash(
    const std::string& hash,
    base::OnceCallback<void(base::expected<base::FilePath, UnpackerError>)>
        callback) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_.AsyncCall(&CrxCacheSynchronous::GetByHash)
      .WithArgs(hash)
      .Then(std::move(callback));
}

void CrxCache::Put(
    const base::FilePath& file,
    const std::string& app_id,
    const std::string& hash,
    base::OnceCallback<void(base::expected<base::FilePath, UnpackerError>)>
        callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_.AsyncCall(&CrxCacheSynchronous::Put)
      .WithArgs(file, app_id, hash)
      .Then(std::move(callback));
}

void CrxCache::RemoveAll(const std::string& app_id,
                         base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_.AsyncCall(&CrxCacheSynchronous::RemoveAll)
      .WithArgs(app_id)
      .Then(std::move(callback));
}

void CrxCache::Discard(const base::FilePath& file, base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_.AsyncCall(&CrxCacheSynchronous::Discard)
      .WithArgs(file)
      .Then(std::move(callback));
}

void CrxCache::RemoveIfNot(const std::vector<std::string>& app_ids,
                           base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_.AsyncCall(&CrxCacheSynchronous::RemoveIfNot)
      .WithArgs(app_ids)
      .Then(std::move(callback));
}

void CrxCache::Flush(base::OnceClosure reply_callback,
                     base::OnceClosure synchronous_done_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::OnceClosure posted_reply =
      reply_callback
          ? base::BindPostTaskToCurrentDefault(std::move(reply_callback))
          : base::OnceClosure();
  delegate_.PostTaskWithThisObject(base::BindOnce(
      [](base::OnceClosure reply_callback,
         base::ScopedClosureRunner synchronous_done_callback,
         const CrxCacheSynchronous&) {
        synchronous_done_callback.RunAndReset();
        if (reply_callback) {
          std::move(reply_callback).Run();
        }
      },
      std::move(posted_reply),
      base::ScopedClosureRunner(std::move(synchronous_done_callback))));
}

}  // namespace update_client
