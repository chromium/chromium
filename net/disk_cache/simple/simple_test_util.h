// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_DISK_CACHE_SIMPLE_SIMPLE_TEST_UTIL_H_
#define NET_DISK_CACHE_SIMPLE_SIMPLE_TEST_UTIL_H_

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "net/disk_cache/disk_cache.h"

namespace base {
class FilePath;
class SequencedTaskRunner;
}  // namespace base

namespace disk_cache {

class CacheFile;

namespace simple_util {

// Immutable array with compile-time bound-checking.
template <typename T, size_t Size>
class ImmutableArray {
 public:
  static const size_t size = Size;

  explicit ImmutableArray(
      const base::RepeatingCallback<T(size_t index)>& initializer) {
    for (size_t i = 0; i < size; ++i)
      data_[i] = initializer.Run(i);
  }

  template <size_t Index>
  const T& at() const {
    static_assert(Index < size, "array out of bounds");
    return data_[Index];
  }

 private:
  std::array<T, size> data_;
};

// Creates a corrupt file to be used in tests.
bool CreateCorruptFileForTests(const std::string& key,
                               const base::FilePath& cache_path);

// Removes the key SHA256 from an entry.
bool RemoveKeySHA256FromEntry(const std::string& key,
                              const base::FilePath& cache_path);

// Modifies the key SHA256 from an entry so that it is corrupt.
bool CorruptKeySHA256FromEntry(const std::string& key,
                               const base::FilePath& cache_path);

// Modifies the stream 0 length field from an entry so it is invalid.
bool CorruptStream0LengthFromEntry(const std::string& key,
                                   const base::FilePath& cache_path);

struct RecordedFileOp {
  enum class Kind { kRead, kWrite, kSetLength };

  RecordedFileOp();
  RecordedFileOp(std::string filename,
                 Kind kind,
                 int64_t offset_or_length,
                 std::vector<uint8_t> data = {});
  RecordedFileOp(const RecordedFileOp&);
  RecordedFileOp& operator=(const RecordedFileOp&);
  RecordedFileOp(RecordedFileOp&&) noexcept;
  RecordedFileOp& operator=(RecordedFileOp&&) noexcept;
  ~RecordedFileOp();

  std::string filename;
  Kind kind = Kind::kWrite;
  int64_t offset_or_length = 0;
  // Populated only for `kWrite`; empty for `kRead` and `kSetLength`.
  std::vector<uint8_t> data;
};

void PrintTo(const RecordedFileOp& op, std::ostream* os);

// Thread-safe recorder and fault-injection state for `CacheFile` and
// `BackendFileOperations` calls across SimpleCache worker sequences and the
// test thread. All mutable state is synchronized by `lock_`.
class RecordingFileOpsState
    : public base::RefCountedThreadSafe<RecordingFileOpsState> {
 public:
  using FaultPredicate = base::RepeatingCallback<bool(const RecordedFileOp&)>;

  RecordingFileOpsState();
  RecordingFileOpsState(const RecordingFileOpsState&) = delete;
  RecordingFileOpsState& operator=(const RecordingFileOpsState&) = delete;

  void ClearOps();
  std::vector<RecordedFileOp> TakeOps();
  std::vector<std::string> TakeOpenedNames();
  std::vector<std::string> TakeDeletedNames();

  // Causes matching Write/SetLength ops to fail without executing on the
  // underlying file. When `capture_snapshot` is true, reads and stores the full
  // file contents immediately before injecting the first matching fault (read
  // via `TakePreFaultSnapshot()`).
  void SetFaultPredicate(FaultPredicate predicate,
                         bool capture_snapshot = false);
  void ClearFaultPredicate();
  std::optional<std::vector<uint8_t>> TakePreFaultSnapshot();

  void RecordOpen(const base::FilePath& path);
  void RecordDelete(const base::FilePath& path);
  void RecordRead(std::string filename, int64_t offset);
  bool RecordAndCheck(RecordedFileOp op, CacheFile* inner);

 private:
  friend class base::RefCountedThreadSafe<RecordingFileOpsState>;
  ~RecordingFileOpsState();

  base::Lock lock_;
  std::vector<RecordedFileOp> ops_ GUARDED_BY(lock_);
  std::vector<std::string> opened_names_ GUARDED_BY(lock_);
  std::vector<std::string> deleted_names_ GUARDED_BY(lock_);
  FaultPredicate fault_predicate_ GUARDED_BY(lock_);
  bool capture_snapshot_ GUARDED_BY(lock_) = false;
  std::optional<std::vector<uint8_t>> pre_fault_snapshot_ GUARDED_BY(lock_);
};

// `BackendFileOperationsFactory` wrapping `TrivialFileOperations` to record
// opens, deletes, reads, writes, and resizes and inject faults via `state`.
class RecordingFileOperationsFactory : public BackendFileOperationsFactory {
 public:
  explicit RecordingFileOperationsFactory(
      scoped_refptr<RecordingFileOpsState> state);
  RecordingFileOperationsFactory(const RecordingFileOperationsFactory&) =
      delete;
  RecordingFileOperationsFactory& operator=(
      const RecordingFileOperationsFactory&) = delete;

  // BackendFileOperationsFactory:
  std::unique_ptr<BackendFileOperations> Create(
      scoped_refptr<base::SequencedTaskRunner> task_runner) override;
  std::unique_ptr<UnboundBackendFileOperations> CreateUnbound() override;

 private:
  // BackendFileOperationsFactory:
  ~RecordingFileOperationsFactory() override;

  const scoped_refptr<RecordingFileOpsState> state_;
};

}  // namespace simple_util
}  // namespace disk_cache

#endif  // NET_DISK_CACHE_SIMPLE_SIMPLE_TEST_UTIL_H_
