// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/disk_cache/simple/simple_backend_impl.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <optional>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "net/base/cache_type.h"
#include "net/base/net_errors.h"
#include "net/base/prioritized_task_runner.h"
#include "net/disk_cache/backend_cleanup_tracker.h"
#include "net/disk_cache/cache_entry_hasher.h"
#include "net/disk_cache/cache_util.h"
#include "net/disk_cache/simple/simple_entry_format.h"
#include "net/disk_cache/simple/simple_entry_impl.h"
#include "net/disk_cache/simple/simple_file_tracker.h"
#include "net/disk_cache/simple/simple_histogram_macros.h"
#include "net/disk_cache/simple/simple_index.h"
#include "net/disk_cache/simple/simple_index_file.h"
#include "net/disk_cache/simple/simple_synchronous_entry.h"
#include "net/disk_cache/simple/simple_util.h"
#include "net/disk_cache/simple/simple_version_upgrade.h"
#include "net/disk_cache/trivial_cache_entry_hasher.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

#if BUILDFLAG(IS_POSIX)
#include <sys/resource.h>
#endif

using base::FilePath;
using base::Time;

namespace disk_cache {

namespace {

// Maximum fraction of the cache that one entry can consume.
constexpr int kMaxFileRatio = 8;

// Native code entries can be large. Rather than increasing the overall cache
// size, allow an individual entry to occupy up to half of the cache.
constexpr int kMaxNativeCodeFileRatio = 2;

// Overrides the above.
constexpr int64_t kMinFileSizeLimit = 5 * 1024 * 1024;

// Global context of all the files we have open --- this permits some to be
// closed on demand if too many FDs are being used, to avoid running out.
SimpleFileTracker* GetSimpleFileTracker() {
  static base::NoDestructor<SimpleFileTracker> file_tracker;
  return file_tracker.get();
}

// Detects if the files in the cache directory match the current disk cache
// backend type and version. If the directory contains no cache, occupies it
// with the fresh structure.
SimpleCacheConsistencyResult FileStructureConsistent(
    BackendFileOperations* file_operations,
    const base::FilePath& path,
    net::CacheType cache_type) {
  if (!file_operations->PathExists(path) &&
      !file_operations->CreateDirectory(path)) {
    LOG(ERROR) << "Failed to create directory: " << path.LossyDisplayName();
    return SimpleCacheConsistencyResult::kCreateDirectoryFailed;
  }
  return disk_cache::UpgradeSimpleCacheOnDisk(file_operations, path,
                                              cache_type);
}

// A context used by a BarrierCompletionCallback to track state.
struct BarrierContext {
  explicit BarrierContext(net::CompletionOnceCallback final_callback,
                          int expected)
      : final_callback_(std::move(final_callback)), expected(expected) {}

  net::CompletionOnceCallback final_callback_;
  const int expected;
  int count = 0;
  bool had_error = false;
};

void BarrierCompletionCallbackImpl(
    BarrierContext* context,
    int result) {
  DCHECK_GT(context->expected, context->count);
  if (context->had_error)
    return;
  if (result != net::OK) {
    context->had_error = true;
    std::move(context->final_callback_).Run(result);
    return;
  }
  ++context->count;
  if (context->count == context->expected)
    std::move(context->final_callback_).Run(net::OK);
}

// A barrier completion callback is a repeatable callback that waits for
// |count| successful results before invoking |final_callback|. In the case of
// an error, the first error is passed to |final_callback| and all others
// are ignored.
base::RepeatingCallback<void(int)> MakeBarrierCompletionCallback(
    int count,
    net::CompletionOnceCallback final_callback) {
  BarrierContext* context =
      new BarrierContext(std::move(final_callback), count);
  return base::BindRepeating(&BarrierCompletionCallbackImpl,
                             base::Owned(context));
}

// A short bindable thunk that ensures a completion callback is always called
// after running an operation asynchronously. Checks for backend liveness first.
void RunOperationAndCallback(
    base::WeakPtr<SimpleBackendImpl> backend,
    base::OnceCallback<net::Error(net::CompletionOnceCallback)> operation,
    net::CompletionOnceCallback operation_callback) {
  if (!backend)
    return;

  auto split_callback = base::SplitOnceCallback(std::move(operation_callback));
  const int operation_result =
      std::move(operation).Run(std::move(split_callback.first));
  if (operation_result != net::ERR_IO_PENDING && split_callback.second)
    std::move(split_callback.second).Run(operation_result);
}

// Same but for things that work with EntryResult.
void RunEntryResultOperationAndCallback(
    base::WeakPtr<SimpleBackendImpl> backend,
    base::OnceCallback<EntryResult(EntryResultCallback)> operation,
    EntryResultCallback operation_callback) {
  if (!backend)
    return;

  auto split_callback = base::SplitOnceCallback(std::move(operation_callback));
  EntryResult operation_result =
      std::move(operation).Run(std::move(split_callback.first));
  if (operation_result.net_error() != net::ERR_IO_PENDING &&
      split_callback.second) {
    std::move(split_callback.second).Run(std::move(operation_result));
  }
}

void RecordIndexLoad(net::CacheType cache_type,
                     base::TimeTicks constructed_since,
                     int result) {
  const base::TimeDelta creation_to_index = base::TimeTicks::Now() -
                                            constructed_since;
  if (result == net::OK) {
    SIMPLE_CACHE_UMA(TIMES, "CreationToIndex", cache_type, creation_to_index);
  } else {
    SIMPLE_CACHE_UMA(TIMES,
                     "CreationToIndexFail", cache_type, creation_to_index);
  }
}

SimpleEntryImpl::OperationsMode CacheTypeToOperationsMode(net::CacheType type) {
  return (type == net::DISK_CACHE || type == net::GENERATED_BYTE_CODE_CACHE ||
          type == net::GENERATED_NATIVE_CODE_CACHE ||
          type == net::GENERATED_WEBUI_BYTE_CODE_CACHE)
             ? SimpleEntryImpl::OPTIMISTIC_OPERATIONS
             : SimpleEntryImpl::NON_OPTIMISTIC_OPERATIONS;
}

}  // namespace

class SimpleBackendImpl::ActiveEntryProxy
    : public SimpleEntryImpl::ActiveEntryProxy {
 public:
  ~ActiveEntryProxy() override {
    if (backend_) {
      DCHECK_EQ(1U, backend_->active_entries_.count(entry_hash_));
      backend_->active_entries_.erase(entry_hash_);
    }
  }

  static std::unique_ptr<SimpleEntryImpl::ActiveEntryProxy> Create(
      int64_t entry_hash,
      base::WeakPtr<SimpleBackendImpl> backend) {
    return base::WrapUnique(
        new ActiveEntryProxy(entry_hash, std::move(backend)));
  }

 private:
  ActiveEntryProxy(uint64_t entry_hash,
                   base::WeakPtr<SimpleBackendImpl> backend)
      : entry_hash_(entry_hash), backend_(std::move(backend)) {}

  uint64_t entry_hash_;
  base::WeakPtr<SimpleBackendImpl> backend_;
};

// The entries of one DoomEntries() batch. A worker deletes their files one
// entry at a time, in order, except that entries an operation waits for go
// first. The backend can then end the doom of each of those as soon as its
// files are gone, rather than after the whole batch.
//
// Uses RefCountedDeleteOnSequence so non-thread-safe backend-sequence members
// (`post_doom_waiting_`, `cleanup_tracker_`) are always destroyed on the
// backend sequence even if the last reference drops on the worker thread.
// Retaining those members here ensures that destroying `SimpleBackendImpl`
// mid-batch still unblocks optimistically created post-doom `SimpleEntryImpl`
// instances and keeps `BackendCleanupTracker` alive until all files are
// deleted.
class SimpleBackendImpl::MassDoom
    : public base::RefCountedDeleteOnSequence<MassDoom> {
 public:
  enum class PrioritizeResult {
    // The worker will call OnEntryDeleted() once the files are gone.
    kWillNotify,
    // The files are already deleted, and the worker won't call back for them.
    kAlreadyDeleted,
  };

  MassDoom(std::vector<uint64_t> entry_hashes,
           base::WeakPtr<SimpleBackendImpl> backend,
           scoped_refptr<SimplePostOperationWaiterTable> post_doom_waiting,
           scoped_refptr<BackendCleanupTracker> cleanup_tracker)
      : base::RefCountedDeleteOnSequence<MassDoom>(
            base::SequencedTaskRunner::GetCurrentDefault()),
        entry_hashes_(std::move(entry_hashes)),
        cleanup_tracker_(std::move(cleanup_tracker)),
        backend_(std::move(backend)),
        post_doom_waiting_(std::move(post_doom_waiting)) {
    CHECK(!entry_hashes_.empty());
    CHECK(post_doom_waiting_);
    deleted_.reserve(entry_hashes_.size());
  }

  MassDoom(const MassDoom&) = delete;
  MassDoom& operator=(const MassDoom&) = delete;

  const std::vector<uint64_t>& entry_hashes() const { return entry_hashes_; }

  // Called on the backend sequence. Moves `entry_hash` to the front of the
  // queue, unless its files are already deleted.
  PrioritizeResult Prioritize(uint64_t entry_hash) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(backend_sequence_checker_);
    base::AutoLock auto_lock(lock_);
    if (deleted_.contains(entry_hash)) {
      return PrioritizeResult::kAlreadyDeleted;
    }
    if (prioritized_.insert(entry_hash).second) {
      to_delete_first_.push_back(entry_hash);
    }
    return PrioritizeResult::kWillNotify;
  }

  // Called on the backend sequence when the files of `entry_hash` have been
  // deleted (either detected synchronously in FindPostDoom() or posted by
  // DeleteFiles() after Prioritize()). Ends the doom of `entry_hash` if this
  // batch still owns it.
  void OnEntryDeleted(uint64_t entry_hash) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(backend_sequence_checker_);
    if (!completed_entries_.insert(entry_hash).second) {
      return;
    }
    if (backend_) {
      CHECK_EQ(backend_->mass_doom_entries_.erase(entry_hash), 1u);
    }
    // `OnOperationComplete()` runs all waiters queued for `entry_hash`:
    // - Queued backend ops (OpenEntry, CreateEntry, DoomEntry, etc.) bind
    //   `WeakPtr<SimpleBackendImpl>`, so they safely cancel themselves when
    //   `backend_` is already gone.
    // - Optimistically created post-doom `SimpleEntryImpl` instances run
    //   `NotifyDoomBeforeCreateComplete()` even after `backend_` is destroyed,
    //   preventing them (and their `BackendCleanupTracker`) from leaking.
    // - A waiter may also delete `backend_` synchronously, so mutate backend
    //   state first; `this` stays alive via the caller's `scoped_refptr`.
    post_doom_waiting_->OnOperationComplete(entry_hash);
  }

  // Runs on the worker. Returns net::OK if all the files were deleted.
  int DeleteFiles(
      const base::FilePath& path,
      net::CacheType cache_type,
      std::unique_ptr<UnboundBackendFileOperations> unbound_file_operations) {
    auto file_operations = unbound_file_operations->Bind(
        base::SequencedTaskRunner::GetCurrentDefault());
    bool deleted_all = true;
    while (std::optional<uint64_t> entry_hash = TakeNext()) {
      deleted_all = SimpleSynchronousEntry::DeleteFilesForEntryHash(
                        path, cache_type, *entry_hash, file_operations.get()) &&
                    deleted_all;
      if (MarkDeleted(*entry_hash) == MarkDeletedResult::kNotifyBackend) {
        owning_task_runner()->PostTask(
            FROM_HERE, base::BindOnce(&MassDoom::OnEntryDeleted,
                                      base::WrapRefCounted(this), *entry_hash));
      }
    }
    return deleted_all ? net::OK : net::ERR_FAILED;
  }

  // Runs on the backend sequence once DeleteFiles() has finished deleting all
  // files in the batch.
  void Complete(CompletionOnceCallback callback, int result) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(backend_sequence_checker_);

    // Skip entries whose doom ended early. Extract the rest and clear
    // `mass_doom_entries_` before running any waiters, since a waiter may
    // delete `backend_` or start a new doom for the same hash.
    base::span<const uint64_t> remaining;
    std::vector<uint64_t> filtered_remaining;
    if (completed_entries_.empty()) {
      remaining = entry_hashes_;
    } else {
      CHECK_GE(entry_hashes_.size(), completed_entries_.size());
      filtered_remaining.reserve(entry_hashes_.size() -
                                 completed_entries_.size());
      for (uint64_t entry_hash : entry_hashes_) {
        if (!completed_entries_.contains(entry_hash)) {
          filtered_remaining.push_back(entry_hash);
        }
      }
      remaining = filtered_remaining;
    }
    completed_entries_.clear();

    if (backend_) {
      for (uint64_t entry_hash : remaining) {
        CHECK_EQ(backend_->mass_doom_entries_.erase(entry_hash), 1u);
      }
    }

    // See comment in `OnEntryDeleted()` regarding waiter cancellation when
    // `!backend_` vs. unblocking optimistically created post-doom entries.
    scoped_refptr<SimplePostOperationWaiterTable> post_doom_waiting =
        std::move(post_doom_waiting_);
    for (uint64_t entry_hash : remaining) {
      post_doom_waiting->OnOperationComplete(entry_hash);
    }
    post_doom_waiting.reset();

    // Per the Backend contract, do not invoke backend operation callbacks after
    // the backend is destroyed. Reset `callback` explicitly before releasing
    // `cleanup_tracker_` so teardown order does not depend on parameter
    // destruction order.
    if (backend_) {
      std::move(callback).Run(result);
    } else {
      callback.Reset();
    }
    cleanup_tracker_.reset();
  }

 private:
  friend class base::RefCountedDeleteOnSequence<MassDoom>;
  friend class base::DeleteHelper<MassDoom>;

  enum class MarkDeletedResult {
    // Prioritize() was called for the entry, so the backend is waiting on it.
    kNotifyBackend,
    // Nothing waits on the entry. Complete() ends its doom.
    kNoNotification,
  };

  ~MassDoom() { DCHECK_CALLED_ON_VALID_SEQUENCE(backend_sequence_checker_); }

  // Returns the next entry to delete, or nullopt if none is left.
  std::optional<uint64_t> TakeNext() {
    base::AutoLock auto_lock(lock_);
    while (!to_delete_first_.empty()) {
      const uint64_t entry_hash = to_delete_first_.front();
      to_delete_first_.pop_front();
      if (!deleted_.contains(entry_hash)) {
        return entry_hash;
      }
    }
    while (next_in_order_ < entry_hashes_.size()) {
      const uint64_t entry_hash = entry_hashes_[next_in_order_++];
      if (!deleted_.contains(entry_hash)) {
        return entry_hash;
      }
    }
    return std::nullopt;
  }

  MarkDeletedResult MarkDeleted(uint64_t entry_hash) {
    base::AutoLock auto_lock(lock_);
    deleted_.insert(entry_hash);
    return prioritized_.contains(entry_hash)
               ? MarkDeletedResult::kNotifyBackend
               : MarkDeletedResult::kNoNotification;
  }

  const std::vector<uint64_t> entry_hashes_;

  // Accessed only on `owning_task_runner()` (where `~MassDoom()` also runs).
  SEQUENCE_CHECKER(backend_sequence_checker_);
  // Destroyed after every other backend-sequence field.
  scoped_refptr<BackendCleanupTracker> cleanup_tracker_
      GUARDED_BY_CONTEXT(backend_sequence_checker_);
  base::WeakPtr<SimpleBackendImpl> backend_
      GUARDED_BY_CONTEXT(backend_sequence_checker_);
  scoped_refptr<SimplePostOperationWaiterTable> post_doom_waiting_
      GUARDED_BY_CONTEXT(backend_sequence_checker_);
  // Entries of this batch whose doom has already ended early on the backend
  // sequence (via FindPostDoom() or OnEntryDeleted()).
  absl::flat_hash_set<uint64_t> completed_entries_
      GUARDED_BY_CONTEXT(backend_sequence_checker_);

  // Shared between the backend sequence and the worker sequence.
  base::Lock lock_;
  size_t next_in_order_ GUARDED_BY(lock_) = 0;
  base::circular_deque<uint64_t> to_delete_first_ GUARDED_BY(lock_);
  absl::flat_hash_set<uint64_t> prioritized_ GUARDED_BY(lock_);
  absl::flat_hash_set<uint64_t> deleted_ GUARDED_BY(lock_);
};

SimpleBackendImpl::SimpleBackendImpl(
    scoped_refptr<BackendFileOperationsFactory> file_operations_factory,
    const FilePath& path,
    scoped_refptr<BackendCleanupTracker> cleanup_tracker,
    SimpleFileTracker* file_tracker,
    int64_t max_bytes,
    net::CacheType cache_type,
    std::unique_ptr<CacheEntryHasher> entry_hasher,
    net::NetLog* net_log)
    : Backend(cache_type),
      entry_hasher_(entry_hasher ? std::move(entry_hasher)
                                 : std::make_unique<TrivialCacheEntryHasher>()),
      file_operations_factory_(
          file_operations_factory
              ? std::move(file_operations_factory)
              : base::MakeRefCounted<TrivialFileOperationsFactory>()),
      cleanup_tracker_(std::move(cleanup_tracker)),
      file_tracker_(file_tracker ? file_tracker : GetSimpleFileTracker()),
      path_(path),
      orig_max_size_(max_bytes),
      entry_operations_mode_(CacheTypeToOperationsMode(cache_type)),
      post_doom_waiting_(
          base::MakeRefCounted<SimplePostOperationWaiterTable>()),
      post_open_by_hash_waiting_(
          base::MakeRefCounted<SimplePostOperationWaiterTable>()),
      net_log_(net_log) {
  // Treat negative passed-in sizes same as in other backends, as default.
  if (orig_max_size_ < 0)
    orig_max_size_ = 0;
}

SimpleBackendImpl::~SimpleBackendImpl() {
  // Write the index out if there is a pending write from a
  // previous operation.
  if (index_->HasPendingWrite())
    index_->WriteToDisk(SimpleIndex::INDEX_WRITE_REASON_SHUTDOWN);
}

void SimpleBackendImpl::SetTaskRunnerForTesting(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  prioritized_task_runner_ =
      base::MakeRefCounted<net::PrioritizedTaskRunner>(kWorkerPoolTaskTraits);
  prioritized_task_runner_->SetTaskRunnerForTesting(  // IN-TEST
      std::move(task_runner));
}

void SimpleBackendImpl::Init(CompletionOnceCallback completion_callback) {
  auto index_task_runner = base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::WithBaseSyncPrimitives(),
       base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN});

  prioritized_task_runner_ =
      base::MakeRefCounted<net::PrioritizedTaskRunner>(kWorkerPoolTaskTraits);

  index_ = std::make_unique<SimpleIndex>(
      base::SequencedTaskRunner::GetCurrentDefault(), cleanup_tracker_.get(),
      this, GetCacheType(),
      std::make_unique<SimpleIndexFile>(
          index_task_runner, file_operations_factory_, GetCacheType(), path_));
  index_->ExecuteWhenReady(
      base::BindOnce(&RecordIndexLoad, GetCacheType(), base::TimeTicks::Now()));

  auto file_operations = file_operations_factory_->Create(index_task_runner);
  index_task_runner->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&SimpleBackendImpl::InitCacheStructureOnDisk,
                     std::move(file_operations), path_, orig_max_size_,
                     GetCacheType()),
      base::BindOnce(&SimpleBackendImpl::InitializeIndex,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(completion_callback)));
}

int64_t SimpleBackendImpl::MaxFileSize() const {
  uint64_t file_size_ratio = GetCacheType() == net::GENERATED_NATIVE_CODE_CACHE
                                 ? kMaxNativeCodeFileRatio
                                 : kMaxFileRatio;
  return std::max(
      base::saturated_cast<int64_t>(index_->max_size() / file_size_ratio),
      kMinFileSizeLimit);
}

scoped_refptr<SimplePostOperationWaiterTable> SimpleBackendImpl::OnDoomStart(
    uint64_t entry_hash) {
  post_doom_waiting_->OnOperationStart(entry_hash);
  return post_doom_waiting_;
}

void SimpleBackendImpl::DoomEntries(std::vector<uint64_t>* entry_hashes,
                                    net::CompletionOnceCallback callback) {
  std::vector<uint64_t> mass_doom_entry_hashes(std::move(*entry_hashes));

  std::vector<uint64_t> to_doom_individually_hashes;

  // For each of the entry hashes, there are two cases:
  // 1. There are corresponding entries in active set, pending doom, or both
  //    sets, and so the hash should be doomed individually to avoid flakes.
  // 2. The hash is not in active use at all, so its files can be deleted in
  //    the MassDoom batch.
  std::erase_if(mass_doom_entry_hashes, [&](uint64_t entry_hash) {
    if (!active_entries_.contains(entry_hash) &&
        !post_doom_waiting_->Has(entry_hash)) {
      return false;
    }
    to_doom_individually_hashes.push_back(entry_hash);
    return true;
  });

  // Invoke `callback` asynchronously even when there is nothing to doom, per
  // the SimpleIndexDelegate contract, unless the backend is destroyed first.
  if (to_doom_individually_hashes.empty() && mass_doom_entry_hashes.empty()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<SimpleBackendImpl> backend,
                          CompletionOnceCallback callback) {
                         if (backend) {
                           std::move(callback).Run(net::OK);
                         }
                       },
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  const size_t barrier_count = to_doom_individually_hashes.size() +
                               (mass_doom_entry_hashes.empty() ? 0 : 1);
  base::RepeatingCallback<void(int)> barrier_callback =
      MakeBarrierCompletionCallback(barrier_count, std::move(callback));
  for (uint64_t entry_hash : to_doom_individually_hashes) {
    const int doom_result = DoomEntryFromHash(entry_hash, barrier_callback);
    DCHECK_EQ(net::ERR_IO_PENDING, doom_result);
    index_->Remove(entry_hash);
  }

  if (mass_doom_entry_hashes.empty()) {
    return;
  }

  scoped_refptr<SimplePostOperationWaiterTable> post_doom_waiting;
  for (uint64_t entry_hash : mass_doom_entry_hashes) {
    index_->Remove(entry_hash);
    post_doom_waiting = OnDoomStart(entry_hash);
  }

  auto mass_doom = base::MakeRefCounted<MassDoom>(
      std::move(mass_doom_entry_hashes), weak_ptr_factory_.GetWeakPtr(),
      std::move(post_doom_waiting), cleanup_tracker_);
  mass_doom_entries_.reserve(mass_doom_entries_.size() +
                             mass_doom->entry_hashes().size());
  for (uint64_t entry_hash : mass_doom->entry_hashes()) {
    CHECK(mass_doom_entries_.emplace(entry_hash, mass_doom).second);
  }

  // We don't use priorities (i.e., `prioritized_task_runner_`) here because
  // we don't actually have them here (since this is for eviction based on
  // index).
  auto task_runner =
      base::ThreadPool::CreateSequencedTaskRunner(kWorkerPoolTaskTraits);
  task_runner->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&MassDoom::DeleteFiles, mass_doom, path_, GetCacheType(),
                     file_operations_factory_->CreateUnbound()),
      base::BindOnce(&MassDoom::Complete, mass_doom, barrier_callback));
}

base::expected<int32_t, net::Error> SimpleBackendImpl::GetEntryCount(
    GetEntryCountCallback callback) const {
  // TODO(pasko): Use directory file count when index is not ready.
  return base::ok(index_->GetEntryCount());
}

EntryResult SimpleBackendImpl::OpenEntry(const std::string& key,
                                         net::RequestPriority request_priority,
                                         EntryResultCallback callback) {
  const uint64_t entry_hash = entry_hasher_->GetEntryHashKey(key);

  std::vector<base::OnceClosure>* post_operation = nullptr;
  PostOperationQueue post_operation_queue = PostOperationQueue::kNone;
  scoped_refptr<SimpleEntryImpl> simple_entry = CreateOrFindActiveOrDoomedEntry(
      entry_hash, key, request_priority, post_operation, post_operation_queue);
  if (!simple_entry) {
    if (post_operation_queue == PostOperationQueue::kPostDoom &&
        post_operation->empty() &&
        entry_operations_mode_ == SimpleEntryImpl::OPTIMISTIC_OPERATIONS) {
      // The entry is doomed, and no other backend operations are queued for the
      // entry, thus the open must fail and it's safe to return synchronously.
      net::NetLogWithSource log_for_entry(net::NetLogWithSource::Make(
          net_log_, net::NetLogSourceType::DISK_CACHE_ENTRY));
      log_for_entry.AddEvent(
          net::NetLogEventType::SIMPLE_CACHE_ENTRY_OPEN_CALL);
      log_for_entry.AddEventWithNetErrorCode(
          net::NetLogEventType::SIMPLE_CACHE_ENTRY_OPEN_END, net::ERR_FAILED);
      return EntryResult::MakeError(net::ERR_FAILED);
    }

    base::OnceCallback<EntryResult(EntryResultCallback)> operation =
        base::BindOnce(&SimpleBackendImpl::OpenEntry, base::Unretained(this),
                       key, request_priority);
    post_operation->emplace_back(base::BindOnce(
        &RunEntryResultOperationAndCallback, weak_ptr_factory_.GetWeakPtr(),
        std::move(operation), std::move(callback)));
    return EntryResult::MakeError(net::ERR_IO_PENDING);
  }
  return simple_entry->OpenEntry(std::move(callback));
}

EntryResult SimpleBackendImpl::CreateEntry(
    const std::string& key,
    net::RequestPriority request_priority,
    EntryResultCallback callback) {
  DCHECK_LT(0u, key.size());
  const uint64_t entry_hash = entry_hasher_->GetEntryHashKey(key);

  std::vector<base::OnceClosure>* post_operation = nullptr;
  PostOperationQueue post_operation_queue = PostOperationQueue::kNone;
  scoped_refptr<SimpleEntryImpl> simple_entry = CreateOrFindActiveOrDoomedEntry(
      entry_hash, key, request_priority, post_operation, post_operation_queue);

  // If couldn't grab an entry object due to pending doom, see if circumstances
  // are right for an optimistic create.
  if (!simple_entry && post_operation_queue == PostOperationQueue::kPostDoom) {
    simple_entry = MaybeOptimisticCreateForPostDoom(
        entry_hash, key, request_priority, post_operation);
  }

  // If that doesn't work either, retry this once doom / open by hash is done.
  if (!simple_entry) {
    base::OnceCallback<EntryResult(EntryResultCallback)> operation =
        base::BindOnce(&SimpleBackendImpl::CreateEntry, base::Unretained(this),
                       key, request_priority);
    post_operation->emplace_back(base::BindOnce(
        &RunEntryResultOperationAndCallback, weak_ptr_factory_.GetWeakPtr(),
        std::move(operation), std::move(callback)));
    return EntryResult::MakeError(net::ERR_IO_PENDING);
  }

  return simple_entry->CreateEntry(std::move(callback));
}

EntryResult SimpleBackendImpl::OpenOrCreateEntry(
    const std::string& key,
    net::RequestPriority request_priority,
    EntryResultCallback callback) {
  DCHECK_LT(0u, key.size());
  const uint64_t entry_hash = entry_hasher_->GetEntryHashKey(key);

  std::vector<base::OnceClosure>* post_operation = nullptr;
  PostOperationQueue post_operation_queue = PostOperationQueue::kNone;
  scoped_refptr<SimpleEntryImpl> simple_entry = CreateOrFindActiveOrDoomedEntry(
      entry_hash, key, request_priority, post_operation, post_operation_queue);

  // If couldn't grab an entry object due to pending doom, see if circumstances
  // are right for an optimistic create.
  if (!simple_entry) {
    if (post_operation_queue == PostOperationQueue::kPostDoom) {
      simple_entry = MaybeOptimisticCreateForPostDoom(
          entry_hash, key, request_priority, post_operation);
    }
    if (simple_entry) {
      return simple_entry->CreateEntry(std::move(callback));
    } else {
      // If that doesn't work either, retry this once doom / open by hash is
      // done.
      base::OnceCallback<EntryResult(EntryResultCallback)> operation =
          base::BindOnce(&SimpleBackendImpl::OpenOrCreateEntry,
                         base::Unretained(this), key, request_priority);
      post_operation->emplace_back(base::BindOnce(
          &RunEntryResultOperationAndCallback, weak_ptr_factory_.GetWeakPtr(),
          std::move(operation), std::move(callback)));
      return EntryResult::MakeError(net::ERR_IO_PENDING);
    }
  }

  return simple_entry->OpenOrCreateEntry(std::move(callback));
}

scoped_refptr<SimpleEntryImpl>
SimpleBackendImpl::MaybeOptimisticCreateForPostDoom(
    uint64_t entry_hash,
    const std::string& key,
    net::RequestPriority request_priority,
    std::vector<base::OnceClosure>* post_doom) {
  scoped_refptr<SimpleEntryImpl> simple_entry;
  // We would like to optimistically have create go ahead, for benefit of
  // HTTP cache use. This can only be sanely done if we are the only op
  // serialized after doom's completion.
  if (post_doom->empty() &&
      entry_operations_mode_ == SimpleEntryImpl::OPTIMISTIC_OPERATIONS) {
    simple_entry = base::MakeRefCounted<SimpleEntryImpl>(
        GetCacheType(), path_, cleanup_tracker_.get(), entry_hash,
        entry_operations_mode_, this, file_tracker_, file_operations_factory_,
        net_log_, GetNewEntryPriority(request_priority), request_priority);
    simple_entry->SetKey(key);
    simple_entry->SetActiveEntryProxy(
        ActiveEntryProxy::Create(entry_hash, weak_ptr_factory_.GetWeakPtr()));
    simple_entry->SetCreatePendingDoom();
    std::pair<EntryMap::iterator, bool> insert_result = active_entries_.insert(
        EntryMap::value_type(entry_hash, simple_entry.get()));
    post_doom->emplace_back(base::BindOnce(
        &SimpleEntryImpl::NotifyDoomBeforeCreateComplete, simple_entry));
    DCHECK(insert_result.second);
  }

  return simple_entry;
}

std::vector<base::OnceClosure>* SimpleBackendImpl::FindPostDoom(
    uint64_t entry_hash) {
  std::vector<base::OnceClosure>* post_doom =
      post_doom_waiting_->Find(entry_hash);
  if (!post_doom) {
    return nullptr;
  }
  auto it = mass_doom_entries_.find(entry_hash);
  if (it == mass_doom_entries_.end() ||
      it->second->Prioritize(entry_hash) ==
          MassDoom::PrioritizeResult::kWillNotify) {
    return post_doom;
  }
  // The files are already deleted. If operations are queued, the current one
  // has to go after them, so it can't run yet. OnEntryDeleted() is on its way
  // to run the queue, since those operations came through here first.
  if (!post_doom->empty()) {
    return post_doom;
  }
  scoped_refptr<MassDoom> mass_doom = it->second;
  mass_doom->OnEntryDeleted(entry_hash);
  return nullptr;
}

net::Error SimpleBackendImpl::DoomEntry(const std::string& key,
                                        net::RequestPriority priority,
                                        CompletionOnceCallback callback) {
  const uint64_t entry_hash = entry_hasher_->GetEntryHashKey(key);

  std::vector<base::OnceClosure>* post_operation = nullptr;
  PostOperationQueue post_operation_queue = PostOperationQueue::kNone;
  scoped_refptr<SimpleEntryImpl> simple_entry = CreateOrFindActiveOrDoomedEntry(
      entry_hash, key, priority, post_operation, post_operation_queue);
  if (!simple_entry) {
    // At first glance, it appears exceedingly silly to queue up a doom when we
    // get here with `post_operation_queue == PostOperationQueue::kPostDoom`,
    // e.g. a doom already pending; but it's possible that the sequence of
    // operations is Doom/Create/Doom, in which case the second Doom is not
    // at all redundant.
    base::OnceCallback<net::Error(CompletionOnceCallback)> operation =
        base::BindOnce(&SimpleBackendImpl::DoomEntry, base::Unretained(this),
                       key, priority);
    post_operation->emplace_back(
        base::BindOnce(&RunOperationAndCallback, weak_ptr_factory_.GetWeakPtr(),
                       std::move(operation), std::move(callback)));
    return net::ERR_IO_PENDING;
  }

  return simple_entry->DoomEntry(std::move(callback));
}

net::Error SimpleBackendImpl::DoomAllEntries(CompletionOnceCallback callback) {
  return DoomEntriesBetween(Time(), Time(), std::move(callback));
}

net::Error SimpleBackendImpl::DoomEntriesBetween(
    const Time initial_time,
    const Time end_time,
    CompletionOnceCallback callback) {
  index_->ExecuteWhenReady(base::BindOnce(
      &SimpleBackendImpl::IndexReadyForDoom, weak_ptr_factory_.GetWeakPtr(),
      initial_time, end_time, std::move(callback)));
  return net::ERR_IO_PENDING;
}

net::Error SimpleBackendImpl::DoomEntriesSince(
    const Time initial_time,
    CompletionOnceCallback callback) {
  return DoomEntriesBetween(initial_time, Time(), std::move(callback));
}

int64_t SimpleBackendImpl::CalculateSizeOfAllEntries(
    Int64CompletionOnceCallback callback) {
  index_->ExecuteWhenReady(
      base::BindOnce(&SimpleBackendImpl::IndexReadyForSizeCalculation,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  return net::ERR_IO_PENDING;
}

int64_t SimpleBackendImpl::CalculateSizeOfEntriesBetween(
    base::Time initial_time,
    base::Time end_time,
    Int64CompletionOnceCallback callback) {
  index_->ExecuteWhenReady(
      base::BindOnce(&SimpleBackendImpl::IndexReadyForSizeBetweenCalculation,
                     weak_ptr_factory_.GetWeakPtr(), initial_time, end_time,
                     std::move(callback)));
  return net::ERR_IO_PENDING;
}

class SimpleBackendImpl::SimpleIterator final : public Iterator {
 public:
  explicit SimpleIterator(base::WeakPtr<SimpleBackendImpl> backend)
      : backend_(backend) {}

  // From Backend::Iterator:
  EntryResult OpenNextEntry(EntryResultCallback callback) override {
    return OpenNextEntryWithCallback(
        base::MakeRefCounted<CallbackHolder>(std::move(callback)));
  }

 private:
  // Shared by the retries of one OpenNextEntry() call. References are acquired
  // and released on the backend sequence, so atomic refcounting is unnecessary.
  class CallbackHolder final : public base::RefCounted<CallbackHolder> {
   public:
    explicit CallbackHolder(EntryResultCallback callback)
        : callback_(std::move(callback)) {}

    CallbackHolder(const CallbackHolder&) = delete;
    CallbackHolder& operator=(const CallbackHolder&) = delete;

    void Run(EntryResult result) {
      std::move(callback_).Run(std::move(result));
    }

   private:
    friend class base::RefCounted<CallbackHolder>;
    ~CallbackHolder() = default;

    EntryResultCallback callback_;
  };

  EntryResult OpenNextEntryWithCallback(
      scoped_refptr<CallbackHolder> callback) {
    if (!backend_) {
      return EntryResult::MakeError(net::ERR_FAILED);
    }
    CompletionOnceCallback open_next_entry_impl =
        base::BindOnce(&SimpleIterator::OpenNextEntryImpl,
                       weak_factory_.GetWeakPtr(), std::move(callback));
    backend_->index_->ExecuteWhenReady(std::move(open_next_entry_impl));
    return EntryResult::MakeError(net::ERR_IO_PENDING);
  }

  void OpenNextEntryImpl(scoped_refptr<CallbackHolder> callback,
                         int index_initialization_error_code) {
    if (!backend_) {
      callback->Run(EntryResult::MakeError(net::ERR_FAILED));
      return;
    }
    if (index_initialization_error_code != net::OK) {
      callback->Run(EntryResult::MakeError(
          static_cast<net::Error>(index_initialization_error_code)));
      return;
    }
    if (!hashes_to_enumerate_) {
      hashes_to_enumerate_ = backend_->index()->GetAllHashes();
    }

    while (!hashes_to_enumerate_->empty()) {
      uint64_t entry_hash = hashes_to_enumerate_->back();
      hashes_to_enumerate_->pop_back();
      if (backend_->index()->Has(entry_hash)) {
        EntryResultCallback continue_iteration =
            base::BindOnce(&SimpleIterator::CheckIterationReturnValue,
                           weak_factory_.GetWeakPtr(), callback);
        EntryResult open_result = backend_->OpenEntryFromHash(
            entry_hash, std::move(continue_iteration));
        if (open_result.net_error() == net::ERR_IO_PENDING) {
          return;
        }
        if (open_result.net_error() != net::ERR_FAILED) {
          callback->Run(std::move(open_result));
          return;
        }
      }
    }
    callback->Run(EntryResult::MakeError(net::ERR_FAILED));
  }

  void CheckIterationReturnValue(scoped_refptr<CallbackHolder> callback,
                                 EntryResult result) {
    if (result.net_error() == net::ERR_FAILED) {
      OpenNextEntryWithCallback(std::move(callback));
      return;
    }
    callback->Run(std::move(result));
  }

  base::WeakPtr<SimpleBackendImpl> backend_;
  std::unique_ptr<std::vector<uint64_t>> hashes_to_enumerate_;
  base::WeakPtrFactory<SimpleIterator> weak_factory_{this};
};

std::unique_ptr<Backend::Iterator> SimpleBackendImpl::CreateIterator() {
  return std::make_unique<SimpleIterator>(weak_ptr_factory_.GetWeakPtr());
}

void SimpleBackendImpl::GetStats(base::StringPairs* stats) {
  std::pair<std::string, std::string> item;
  item.first = "Cache type";
  item.second = "Simple Cache";
  stats->push_back(item);
}

void SimpleBackendImpl::OnExternalCacheHit(const std::string& key) {
  index_->UseIfExists(entry_hasher_->GetEntryHashKey(key));
}

uint8_t SimpleBackendImpl::GetEntryInMemoryData(const std::string& key) {
  const uint64_t entry_hash = entry_hasher_->GetEntryHashKey(key);
  return index_->GetEntryInMemoryData(entry_hash);
}

void SimpleBackendImpl::InitializeIndex(CompletionOnceCallback callback,
                                        const DiskStatResult& result) {
  if (result.net_error == net::OK) {
    index_->SetMaxSize(result.max_size);
#if BUILDFLAG(IS_ANDROID)
    if (app_status_listener_getter_) {
      index_->set_app_status_listener_getter(
          std::move(app_status_listener_getter_));
    }
#endif
    index_->Initialize(result.cache_dir_mtime);
  }
  std::move(callback).Run(result.net_error);
}

void SimpleBackendImpl::IndexReadyForDoom(Time initial_time,
                                          Time end_time,
                                          CompletionOnceCallback callback,
                                          int result) {
  if (result != net::OK) {
    std::move(callback).Run(result);
    return;
  }
  std::unique_ptr<std::vector<uint64_t>> removed_key_hashes(
      index_->GetEntriesBetween(initial_time, end_time).release());
  DoomEntries(removed_key_hashes.get(), std::move(callback));
}

void SimpleBackendImpl::IndexReadyForSizeCalculation(
    Int64CompletionOnceCallback callback,
    int result) {
  int64_t rv = result == net::OK ? index_->GetCacheSize() : result;
  std::move(callback).Run(rv);
}

void SimpleBackendImpl::IndexReadyForSizeBetweenCalculation(
    base::Time initial_time,
    base::Time end_time,
    Int64CompletionOnceCallback callback,
    int result) {
  int64_t rv = result == net::OK
                   ? index_->GetCacheSizeBetween(initial_time, end_time)
                   : result;
  std::move(callback).Run(rv);
}

// static
SimpleBackendImpl::DiskStatResult SimpleBackendImpl::InitCacheStructureOnDisk(
    std::unique_ptr<BackendFileOperations> file_operations,
    const base::FilePath& path,
    uint64_t suggested_max_size,
    net::CacheType cache_type) {
  DiskStatResult result;
  result.max_size = suggested_max_size;
  result.net_error = net::OK;
  SimpleCacheConsistencyResult consistency =
      FileStructureConsistent(file_operations.get(), path, cache_type);
  SIMPLE_CACHE_UMA(ENUMERATION, "ConsistencyResult2", cache_type, consistency);

  // If the cache structure is inconsistent make a single attempt at
  // recovering it.  Previously there were bugs that could cause a partially
  // written fake index file to be left in an otherwise empty cache.  In
  // that case we can delete the index files and start over.  Also, some
  // consistency failures may leave an empty directory directly and we can
  // retry those cases as well.
  if (!IsOK(consistency)) {
    bool deleted_files = disk_cache::DeleteIndexFilesIfCacheIsEmpty(path);
    SIMPLE_CACHE_UMA(BOOLEAN, "DidDeleteIndexFilesAfterFailedConsistency",
                     cache_type, deleted_files);
    if (base::IsDirectoryEmpty(path)) {
      SimpleCacheConsistencyResult orig_consistency = consistency;
      consistency =
          FileStructureConsistent(file_operations.get(), path, cache_type);
      SIMPLE_CACHE_UMA(ENUMERATION, "RetryConsistencyResult", cache_type,
                       consistency);
      if (IsOK(consistency)) {
        SIMPLE_CACHE_UMA(ENUMERATION,
                         "OriginalConsistencyResultBeforeSuccessfulRetry",
                         cache_type, orig_consistency);
      }
    }
    if (deleted_files) {
      SIMPLE_CACHE_UMA(ENUMERATION, "ConsistencyResultAfterIndexFilesDeleted",
                       cache_type, consistency);
    }
  }

  if (!IsOK(consistency)) {
    LOG(ERROR) << "Simple Cache Backend: wrong file structure on disk: "
               << static_cast<int>(consistency)
               << " path: " << path.LossyDisplayName();
    result.net_error = net::ERR_FAILED;
  } else {
    std::optional<base::File::Info> file_info =
        file_operations->GetFileInfo(path);
    if (!file_info.has_value()) {
      // Something deleted the directory between when we set it up and the
      // mstat; this is not uncommon on some test fixtures which erase their
      // tempdir while some worker threads may still be running.
      LOG(ERROR) << "Simple Cache Backend: cache directory inaccessible right "
                    "after creation; path: "
                 << path.LossyDisplayName();
      result.net_error = net::ERR_FAILED;
    } else {
      result.cache_dir_mtime = file_info->last_modified;
      if (!result.max_size) {
        result.max_size =
            disk_cache::PreferredCacheSizeForPath(path, cache_type).InBytes();
        DCHECK(result.max_size);
      }
    }
  }
  return result;
}

scoped_refptr<SimpleEntryImpl>
SimpleBackendImpl::CreateOrFindActiveOrDoomedEntry(
    const uint64_t entry_hash,
    const std::string& key,
    net::RequestPriority request_priority,
    std::vector<base::OnceClosure>*& post_operation,
    PostOperationQueue& post_operation_queue) {
  DCHECK_EQ(entry_hash, entry_hasher_->GetEntryHashKey(key));

  // If there is a doom pending, we would want to serialize after it.
  std::vector<base::OnceClosure>* post_doom = FindPostDoom(entry_hash);
  if (post_doom) {
    post_operation = post_doom;
    post_operation_queue = PostOperationQueue::kPostDoom;
    return nullptr;
  }

  std::pair<EntryMap::iterator, bool> insert_result =
      active_entries_.insert(EntryMap::value_type(entry_hash, nullptr));
  EntryMap::iterator& it = insert_result.first;
  const bool did_insert = insert_result.second;
  if (did_insert) {
    SimpleEntryImpl* entry = it->second = new SimpleEntryImpl(
        GetCacheType(), path_, cleanup_tracker_.get(), entry_hash,
        entry_operations_mode_, this, file_tracker_, file_operations_factory_,
        net_log_, GetNewEntryPriority(request_priority), request_priority);
    entry->SetKey(key);
    entry->SetActiveEntryProxy(
        ActiveEntryProxy::Create(entry_hash, weak_ptr_factory_.GetWeakPtr()));
  }
  // TODO(jkarlin): In case of recycling a half-closed entry, we might want to
  // update its priority.
  DCHECK(it->second);
  // It's possible, but unlikely, that we have an entry hash collision with a
  // currently active entry, or we may not know the key of active entry yet,
  // since it's being opened by hash.
  if (key != it->second->key()) {
    DCHECK(!did_insert);
    if (it->second->key().has_value()) {
      // Collision case.
      it->second->Doom();
      DCHECK_EQ(0U, active_entries_.count(entry_hash));
      DCHECK(post_doom_waiting_->Has(entry_hash));
      // Re-run ourselves to handle the now-pending doom.
      return CreateOrFindActiveOrDoomedEntry(entry_hash, key, request_priority,
                                             post_operation,
                                             post_operation_queue);
    } else {
      // Open by hash case.
      post_operation = post_open_by_hash_waiting_->Find(entry_hash);
      CHECK(post_operation);
      post_operation_queue = PostOperationQueue::kPostOpenByHash;
      return nullptr;
    }
  }
  return base::WrapRefCounted(it->second);
}

EntryResult SimpleBackendImpl::OpenEntryFromHash(uint64_t entry_hash,
                                                 EntryResultCallback callback) {
  std::vector<base::OnceClosure>* post_doom = FindPostDoom(entry_hash);
  if (post_doom) {
    base::OnceCallback<EntryResult(EntryResultCallback)> operation =
        base::BindOnce(&SimpleBackendImpl::OpenEntryFromHash,
                       base::Unretained(this), entry_hash);
    // TODO(crbug.com/40105434) The cancellation behavior looks wrong.
    post_doom->emplace_back(base::BindOnce(
        &RunEntryResultOperationAndCallback, weak_ptr_factory_.GetWeakPtr(),
        std::move(operation), std::move(callback)));
    return EntryResult::MakeError(net::ERR_IO_PENDING);
  }

  std::pair<EntryMap::iterator, bool> insert_result =
      active_entries_.insert(EntryMap::value_type(entry_hash, nullptr));
  EntryMap::iterator& it = insert_result.first;
  const bool did_insert = insert_result.second;

  // This needs to be here to keep the new entry alive until ->OpenEntry.
  scoped_refptr<SimpleEntryImpl> simple_entry;
  if (did_insert) {
    simple_entry = base::MakeRefCounted<SimpleEntryImpl>(
        GetCacheType(), path_, cleanup_tracker_.get(), entry_hash,
        entry_operations_mode_, this, file_tracker_, file_operations_factory_,
        net_log_, GetNewEntryPriority(net::HIGHEST));
    it->second = simple_entry.get();
    simple_entry->SetActiveEntryProxy(
        ActiveEntryProxy::Create(entry_hash, weak_ptr_factory_.GetWeakPtr()));
    post_open_by_hash_waiting_->OnOperationStart(entry_hash);
    callback = base::BindOnce(&SimpleBackendImpl::OnEntryOpenedFromHash,
                              weak_ptr_factory_.GetWeakPtr(), entry_hash,
                              std::move(callback));
  }

  // Note: the !did_insert case includes when another OpenEntryFromHash is
  // pending; we don't care since that one will take care of the queue and we
  // don't need to check for key collisions.
  return it->second->OpenEntry(std::move(callback));
}

net::Error SimpleBackendImpl::DoomEntryFromHash(
    uint64_t entry_hash,
    CompletionOnceCallback callback) {
  std::vector<base::OnceClosure>* post_doom = FindPostDoom(entry_hash);
  if (post_doom) {
    base::OnceCallback<net::Error(CompletionOnceCallback)> operation =
        base::BindOnce(&SimpleBackendImpl::DoomEntryFromHash,
                       base::Unretained(this), entry_hash);
    post_doom->emplace_back(
        base::BindOnce(&RunOperationAndCallback, weak_ptr_factory_.GetWeakPtr(),
                       std::move(operation), std::move(callback)));
    return net::ERR_IO_PENDING;
  }

  auto active_it = active_entries_.find(entry_hash);
  if (active_it != active_entries_.end()) {
    return active_it->second->DoomEntry(std::move(callback));
  }

  // There's no pending dooms, nor any open entry. We can make a trivial
  // call to DoomEntries() to delete this entry.
  std::vector<uint64_t> entry_hash_vector;
  entry_hash_vector.push_back(entry_hash);
  DoomEntries(&entry_hash_vector, std::move(callback));
  return net::ERR_IO_PENDING;
}

void SimpleBackendImpl::OnEntryOpenedFromHash(uint64_t hash,
                                              EntryResultCallback callback,
                                              EntryResult result) {
  post_open_by_hash_waiting_->OnOperationComplete(hash);
  std::move(callback).Run(std::move(result));
}

uint32_t SimpleBackendImpl::GetNewEntryPriority(
    net::RequestPriority request_priority) {
  // Lower priority is better, so give high network priority the least bump.
  return ((net::RequestPriority::MAXIMUM_PRIORITY - request_priority) * 10000) +
         entry_count_++;
}

void SimpleBackendImpl::SetMaxBytes(base::ByteSize max_bytes) {
  index_->SetMaxSize(max_bytes.InBytes());
}

base::ByteSize SimpleBackendImpl::GetMaxBytesForTesting() const {
  return base::ByteSize(index_->max_size());
}

}  // namespace disk_cache
