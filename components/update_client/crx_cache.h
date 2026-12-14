// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_CRX_CACHE_H_
#define COMPONENTS_UPDATE_CLIENT_CRX_CACHE_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "base/types/expected.h"

namespace base {
class FilePath;
}

namespace update_client {

enum class UnpackerError;
class CrxCacheSynchronous;

// A CRX cache is a filesystem-backed cache of files. It keeps files inside a
// particular directory, and uses a metadata file within that directory to
// track data about the entries.
//
// When constructed, the cache loads the existing metadata file in the provided
// directory (restoring a temporary write if needed) and deletes any files in
// the directory that don't have a corresponding entry in the metadata file, as
// well as any metadata entries whose files are missing. The metadata file is
// created after the first Put.
//
// It is unsafe to instantiate multiple CrxCaches with a shared `cache_root`.
//
// The cache maintains only a single cached element per app ID.
class CrxCache : public base::RefCountedThreadSafe<CrxCache> {
 public:
  CrxCache(const CrxCache&) = delete;
  CrxCache& operator=(const CrxCache&) = delete;

  // Constructs a `CrxCache` that operates in `cache_root` and deletes any
  // contents in `cache_root` that do not belong to the cache. If `cache_root`
  // is `std::nullopt`, `GetByHash()` and `Put()` return errors, while
  // `Discard()` still deletes external files.
  explicit CrxCache(std::optional<base::FilePath> cache_root);

  // Returns a multimap of app IDs to hashes that are present in the cache.
  void ListHashesByAppId(
      base::OnceCallback<void(const std::multimap<std::string, std::string>&)>
          callback) const;

  // Returns a cached element with a matching hash. If there is no element
  // cached, returns base::unexpected(kCrxCacheFileNotCached). O(1) lookup.
  void GetByHash(
      const std::string& hash,
      base::OnceCallback<void(base::expected<base::FilePath, UnpackerError>)>
          callback) const;

  // Adds `file` to the cache. Any entries with the same `app_id` are first
  // evicted. The `file` is moved into the cache, `file`'s parent directory (now
  // expected to be empty) is deleted, and the new path to the file is returned.
  // Hashes should be in ASCII. O(N) time.
  void Put(
      const base::FilePath& file,
      const std::string& app_id,
      const std::string& hash,
      base::OnceCallback<void(base::expected<base::FilePath, UnpackerError>)>
          callback);

  // Removes all entries associated with a particular app ID. O(N) time.
  void RemoveAll(const std::string& app_id, base::OnceClosure callback);

  // Deletes `file` unless the cache owns it, then runs `callback` on the
  // calling sequence.
  // - If `file` is the path `GetByHash()` returns for a 64-character ASCII
  //   hex SHA-256 entry, verifies `file` against that hash and evicts the
  //   entry if unreadable or mismatched.
  // - Leaves alone an empty or relative `file`, a `file` containing `..`,
  //   directories or paths ending with a separator, the cache directory,
  //   and anything inside it.
  // - Otherwise deletes `file` if present, and its parent directory if
  //   empty.
  void Discard(const base::FilePath& file, base::OnceClosure callback);

  // Removes all entries that are not associated with any of the listed
  // app IDs. O(N+M) time.
  void RemoveIfNot(const std::vector<std::string>& app_ids,
                   base::OnceClosure callback);

  // Waits for all previously queued cache operations (and their metadata
  // writes) to complete. If non-null, `synchronous_done_callback` is invoked
  // directly on the cache's background sequence, and `reply_callback` is posted
  // back to the calling sequence.
  void Flush(base::OnceClosure reply_callback,
             base::OnceClosure synchronous_done_callback = {});

 private:
  friend class base::RefCountedThreadSafe<CrxCache>;

  // Mutations (`Put()`, `RemoveAll()`, `Discard()`, `RemoveIfNot()`) write
  // `metadata.json` atomically on `delegate_`'s `SKIP_ON_SHUTDOWN` sequence
  // before invoking their callbacks. Operations already running when
  // `ThreadPoolInstance::Shutdown()` begins run to completion, while queued
  // operations that have not started are skipped. Callers with fire-and-forget
  // or in-flight operations that must finish before releasing an external lock
  // or constructing another `CrxCache` on the same `cache_root` should call
  // `Flush()`.
  virtual ~CrxCache();

  SEQUENCE_CHECKER(sequence_checker_);
  base::SequenceBound<CrxCacheSynchronous> delegate_;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_CRX_CACHE_H_
