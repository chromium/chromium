// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Scheduler-loop Quarantine is a quarantine pool behind PartitionAlloc with
// Advanced Checks and `SANITIZED_OBJECT()`.
// Both requests to prevent `free()`d allocation getting released to free-list,
// by passing `FreeFlags::kSchedulerLoopQuarantine` at time of `free()`.
// This will keep these allocations in Scheduler-Loop Quarantine for while.
// TODO(crbug.com/329027914): In addition to the threshold-based purging in
// Scheduler-Loop Quarantine, implement smarter purging strategy to detect
// "empty stack".
//
// - Built on PartitionAlloc: only supports allocations in a known root
// - As fast as PA: SLQ just defers `Free()` handling and may benefit from
// thread
//   cache etc.
// - Thread-safe
// - No allocation time information: triggered on `Free()`
// - Don't use quarantined objects' payload - available for zapping
// - Don't allocate heap memory.
// - Flexible to support several applications
//
// There is one `SchedulerLoopQuarantineRoot` for every `PartitionRoot`,
// and keeps track of size of quarantined allocations etc.
// `SchedulerLoopQuarantineBranch` provides an actual quarantine request
// interface. It belongs to a `SchedulerLoopQuarantineRoot` and there can be
// multiple instances (e.g. one per thread). By having one branch per thread, it
// requires no lock for faster quarantine.
// ┌────────────────────────────┐
// │PartitionRoot               │
// └┬───────────────────────────┘
// ┌▽────────────────────────┐
// │Quarantine Root          │
// └┬───────────┬───────────┬┘
// ┌▽─────────┐┌▽─────────┐┌▽─────────┐
// │Branch 1  ││Branch 2  ││Branch 3  │
// └──────────┘└──────────┘└──────────┘

#ifndef PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_H_
#define PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_H_

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/internal_allocator_forward.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/export_template.h"
#include "partition_alloc/partition_alloc_base/rand_util.h"
#include "partition_alloc/partition_alloc_base/thread_annotations.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread.h"
#include "partition_alloc/partition_alloc_forward.h"
#include "partition_alloc/partition_lock.h"
#include "partition_alloc/partition_stats.h"

namespace partition_alloc {

enum class QuarantineTaskType {
  kNormal,
  kMojoIPC,
};

// The entries a branch holds: their number and their total slot size.
struct SchedulerLoopQuarantineBranchUsage {
  size_t count = 0;
  size_t size_in_bytes = 0;
};

namespace internal {

// Utility to disable thread safety analysis when we know it is safe.
class PA_SCOPED_LOCKABLE FakeScopedGuard {
 public:
  PA_ALWAYS_INLINE explicit FakeScopedGuard(Lock& lock)
      PA_EXCLUSIVE_LOCK_FUNCTION(lock) {}
  // For some reason, defaulting this causes a thread safety annotation failure.
  PA_ALWAYS_INLINE
  ~FakeScopedGuard()  // NOLINT(modernize-use-equals-default)
      PA_UNLOCK_FUNCTION() {}
};

struct SchedulerLoopQuarantineConfig {
  // Capacity for a branch in bytes (only used when `kHasCapacityLimit` is true,
  // i.e., non-thread-bound branches).
  size_t branch_capacity_in_bytes = 0;
  // Leak quarantined allocations at exit.
  bool leak_on_destruction = false;
  bool enable_quarantine = false;
  bool enable_task_controlled_purge = false;
  bool pause_in_between_tasks = false;
  bool exclude_non_ipc_tasks = false;
  // When true (supported on thread-bound branches; silently ignored otherwise),
  // the branch starts disabled on creation until `Activate()` is called on the
  // owning thread.
  bool activate_lazily = false;
  // Accepts allocations up to this bucket size. If the given number does not
  // match bucket size, it is rounded up to next bucket size.
  size_t max_quarantine_size = BucketIndexLookup::kMaxBucketSize;
  // Upper bound for the zapped region in bytes. If an object's usable size
  // exceeds this value, only the first `zap_max` bytes are zapped.
  size_t zap_max = BucketIndexLookup::kMaxBucketSize;
  // When a capacity-limited branch is full, dequarantine enough entries to free
  // up this percentage of the capacity (in addition to the space needed by the
  // incoming entry), instead of just enough to fit the incoming entry. This
  // amortizes the cost of purging over multiple quarantined entries, at the
  // cost of a lower average quarantine occupancy. Clamped to
  // `kMaxPurgeHeadroomPercent`. Only used when `kHasCapacityLimit` is true.
  size_t purge_headroom_percent = 0;
  // For informational purposes only.
  char branch_name[32] = "";
};

inline constexpr size_t kMaxPurgeHeadroomPercent = 50;

enum class QuarantineTarget {
  kMiracleObjects = 0,
  kSanitizedObjects,
};

template <typename Traits>
class PA_COMPONENT_EXPORT(PARTITION_ALLOC) SchedulerLoopQuarantineRoot {
 public:
  explicit SchedulerLoopQuarantineRoot(Traits::Allocator* allocator_root)
      : allocator_root_(allocator_root) {}

  Traits::Allocator* GetAllocatorRoot() { return allocator_root_; }

  // Note: branches publish their stats lazily, so the returned stats may not
  // account for the most recent operations of each branch (up to 64 quarantined
  // entries per branch). Branches publish all their stats when fully purged.
  void AccumulateStats(SchedulerLoopQuarantineStats& stats) const {
    stats.count += count_.load(std::memory_order_relaxed);
    stats.size_in_bytes += size_in_bytes_.load(std::memory_order_relaxed);
    stats.cumulative_count += cumulative_count_.load(std::memory_order_relaxed);
    stats.cumulative_size_in_bytes +=
        cumulative_size_in_bytes_.load(std::memory_order_relaxed);
    stats.quarantine_miss_count +=
        quarantine_miss_count_.load(std::memory_order_relaxed);
  }

 private:
  Traits::Allocator* const allocator_root_;

  // Stats.
  std::atomic_size_t size_in_bytes_ = 0;
  std::atomic_size_t count_ = 0;  // Number of quarantined entries
  std::atomic_size_t cumulative_count_ = 0;
  std::atomic_size_t cumulative_size_in_bytes_ = 0;
  std::atomic_size_t quarantine_miss_count_ = 0;

  template <bool, QuarantineTarget, typename Traits_>
  friend class SchedulerLoopQuarantineBranch;
};

// When set to `thread_bound = true`, the branch is for single-thread use
// (faster).
template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
class SchedulerLoopQuarantineBranch {
 public:
  static constexpr bool kThreadBound = thread_bound;
  // Non-thread-bound branches (`Global` and `SanitizedObject`) do not have
  // task-boundary purging, so they remain capacity-bounded. Thread-bound
  // branches (`kThreadBound = true`) are always capacity-unlimited and purged
  // at task boundaries.
  static constexpr bool kHasCapacityLimit = !kThreadBound;
  using Root = SchedulerLoopQuarantineRoot<Traits>;
  static constexpr size_t kNumExclusions = Traits::kNumExclusions;

  // Maximum `slots_` backing capacity (in entries) retained across end-of-task
  // full purges (`AllowScanlessPurge()` -> `PurgeAllInternal()`). Above this
  // watermark (64 KiB on 64-bit, 32 KiB on 32-bit for
  // `PartitionAllocQuarantineTraits`), a full purge releases the excess backing
  // buffer back to `InternalAllocatorRoot()` so outlier spike tasks on
  // capacity-unlimited thread-bound branches do not retain multi-MB metadata
  // indefinitely. Steady-state tasks at or below this watermark keep their
  // buffer without reallocating.
  static constexpr size_t kMaxRetainedSlotsCapacity = 4096;

  explicit SchedulerLoopQuarantineBranch(
      Traits::Allocator* allocator_root,
      Traits::AllocatorThreadCache* tcache = nullptr);
  SchedulerLoopQuarantineBranch(const SchedulerLoopQuarantineBranch&) = delete;
  SchedulerLoopQuarantineBranch(SchedulerLoopQuarantineBranch&& b) = delete;
  SchedulerLoopQuarantineBranch& operator=(
      const SchedulerLoopQuarantineBranch&) = delete;
  ~SchedulerLoopQuarantineBranch();

  static SchedulerLoopQuarantineBranch* Get();

  void Configure(SchedulerLoopQuarantineRoot<Traits>& root,
                 const SchedulerLoopQuarantineConfig& config)
      PA_LOCKS_EXCLUDED(lock_);
  Root& GetRoot() {
    PA_CHECK(enable_quarantine_ && root_);
    return *root_;
  }

  // Dequarantine all entries **held by this branch**.
  // It is possible that another branch with entries and it remains untouched.
  void Purge() PA_LOCKS_EXCLUDED(lock_);
  // Similar to `Purge()`, but marks this branch as unusable. Can be called
  // multiple times.
  void Destroy() PA_LOCKS_EXCLUDED(lock_);

  // Determines this list contains an object.
  bool IsQuarantinedForTesting(void* object) PA_LOCKS_EXCLUDED(lock_);

  // The stats of the root are updated lazily, see `UnpublishedStats`. This
  // forces an update.
  void PublishStatsForTesting() PA_LOCKS_EXCLUDED(lock_);

  size_t GetSlotsCapacityForTesting() PA_LOCKS_EXCLUDED(lock_);

  // Fast inline predicate matching the early-exit check at the start of
  // `Quarantine()`. When false, `Quarantine()` delegates immediately to
  // `RawFreeWithThreadCache()` without touching stats or acquiring locks.
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE bool IsActive() const {
    return enable_quarantine_ && !pause_quarantine_;
  }

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE bool IsBeingDestructedForDCheck() const {
    return being_destructed_.load(std::memory_order_relaxed);
  }
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

  bool IsQuarantineTarget(internal::BucketSizeDetails size_details) const;

  size_t GetCapacityInBytes() const {
    if constexpr (kHasCapacityLimit) {
      return capacity_limit_.branch_capacity_in_bytes.load(
          std::memory_order_relaxed);
    } else {
      return std::numeric_limits<size_t>::max();
    }
  }

  void Quarantine(Traits::QuarantineUnit unit) PA_LOCKS_EXCLUDED(lock_);

  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE void OnTaskStart(
      QuarantineTaskType task_type = QuarantineTaskType::kNormal)
    requires kThreadBound
  {
    // TODO(crbug.com/586707590): Correct this PA_DCHECK for tests that fork and
    // change tid.
#if !PA_BUILDFLAG(IS_POSIX)
    PA_DCHECK(thread_id_ == Traits::AllocatorInterface::CurrentThreadId());
#endif  // !PA_BUILDFLAG(IS_POSIX)
    task_nesting_depth_++;
    // We only un-pause quarantine on entering the outermost task to avoid
    // decrementing `pause_quarantine_` multiple times in nested tasks.
    if (task_nesting_depth_ == 1) {
      const bool is_mojo_ipc = task_type == QuarantineTaskType::kMojoIPC;
      is_outermost_task_mojo_ipc_ = is_mojo_ipc;
      if (pause_in_between_tasks_ &&
          !(exclude_non_ipc_tasks_ && !is_mojo_ipc)) {
        PA_DCHECK(pause_quarantine_ > 0);
        --pause_quarantine_;  // Un-pause
      } else if (!pause_in_between_tasks_ &&
                 (exclude_non_ipc_tasks_ && !is_mojo_ipc)) {
        ++pause_quarantine_;  // Pause
      }
    }
    // Both features require disallowing scanless purge during task execution.
    if (enable_task_controlled_purge_ || pause_in_between_tasks_ ||
        exclude_non_ipc_tasks_) {
      DisallowScanlessPurge();
    }
  }

  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE void OnTaskFinish(
      QuarantineTaskType task_type = QuarantineTaskType::kNormal)
    requires kThreadBound
  {
    // TODO(crbug.com/586707590): Correct this PA_DCHECK for tests that fork and
    // change tid.
#if !PA_BUILDFLAG(IS_POSIX)
    PA_DCHECK(thread_id_ == Traits::AllocatorInterface::CurrentThreadId());
#endif  // !PA_BUILDFLAG(IS_POSIX)
    // Both features require allowing scanless purge (and potentially purging)
    // after task execution.
    if (enable_task_controlled_purge_ || pause_in_between_tasks_ ||
        exclude_non_ipc_tasks_) {
      AllowScanlessPurge();
    }
    PA_DCHECK(task_nesting_depth_ > 0);
    task_nesting_depth_--;
    // We only restore the paused state on exiting the outermost task.
    if (task_nesting_depth_ == 0) {
      const bool is_mojo_ipc = task_type == QuarantineTaskType::kMojoIPC;
      if (pause_in_between_tasks_ &&
          !(exclude_non_ipc_tasks_ && !is_mojo_ipc)) {
        ++pause_quarantine_;  // Pause
      } else if (!pause_in_between_tasks_ &&
                 (exclude_non_ipc_tasks_ && !is_mojo_ipc)) {
        PA_DCHECK(pause_quarantine_ > 0);
        --pause_quarantine_;  // Un-pause
      }
    }
  }

  // Activates a lazily configured thread-bound branch on its owning thread.
  // No-op if the branch was not configured with `activate_lazily = true` or has
  // already been activated.
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE void Activate()
    requires kThreadBound
  {
#if !PA_BUILDFLAG(IS_POSIX)
    PA_DCHECK(thread_id_ == Traits::AllocatorInterface::CurrentThreadId());
#endif  // !PA_BUILDFLAG(IS_POSIX)
    if (pending_lazy_activation_) {
      pending_lazy_activation_ = false;
      enable_quarantine_ = true;
    }
  }

  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE bool IsPendingLazyActivationForTesting() const
    requires kThreadBound
  {
    return pending_lazy_activation_;
  }

  // Returns whether the next `OnTaskFinish()` call will purge this branch.
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE bool WillPurgeOnTaskFinish()
    requires kThreadBound
  {
    // Always thread-bound; no need to lock.
    FakeScopedGuard guard(lock_);
    return enable_quarantine_ &&
           (enable_task_controlled_purge_ || pause_in_between_tasks_ ||
            exclude_non_ipc_tasks_) &&
           disallow_scanless_purge_ == 1;
  }

  // Returns the entries held by this branch.
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE SchedulerLoopQuarantineBranchUsage GetUsage()
    requires kThreadBound
  {
    // Always thread-bound; no need to lock.
    FakeScopedGuard guard(lock_);
    return {.count = slots_.size(), .size_in_bytes = branch_size_in_bytes_};
  }

  // Once called, all the branches stop purging. This means every branch grows
  // unbounded, potentially resulting in OOM. However, if we know the program
  // is being terminated, this can help reduce hangs.
  static void DangerouslyDisablePurge();

  bool IsQuarantineEnabledForTesting() const { return enable_quarantine_; }

  class ScopedQuarantineExclusion {
    SchedulerLoopQuarantineBranch& branch_;

   public:
    PA_ALWAYS_INLINE explicit ScopedQuarantineExclusion(
        SchedulerLoopQuarantineBranch& branch)
        : branch_(branch) {
      PA_DCHECK(!branch.enable_quarantine_ || kThreadBound);
      ++branch_.pause_quarantine_;
    }
    ScopedQuarantineExclusion(const ScopedQuarantineExclusion&) = delete;
    PA_ALWAYS_INLINE ~ScopedQuarantineExclusion() {
      --branch_.pause_quarantine_;
    }
  };

  int PausedCountForTesting() { return pause_quarantine_; }

 private:
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE void AllowScanlessPurge()
    requires kThreadBound
  {
    // Always thread-bound; no need to lock.
    FakeScopedGuard guard(lock_);

    PA_CHECK(disallow_scanless_purge_ > 0);
    --disallow_scanless_purge_;
    if (disallow_scanless_purge_ == 0 && enable_quarantine_) {
      // Now scanless purge is allowed. Purging at this timing is more
      // performance efficient.
      PurgeAllInternal();
    }
  }

  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE void DisallowScanlessPurge()
    requires kThreadBound
  {
    // Always thread-bound; no need to lock.
    FakeScopedGuard guard(lock_);

    ++disallow_scanless_purge_;
    PA_CHECK(disallow_scanless_purge_ > 0);  // Overflow check.
  }

  // `ToBeFreedArray` is used in `Quarantine` and
  // `PurgeInternalWithDefferedFree`. See the function comment about the
  // purpose. In order to avoid reentrancy issues, we must not deallocate any
  // object in `Quarantine`. So, std::vector is not an option. std::array
  // doesn't deallocate, plus, std::array has perf advantages.
  static constexpr size_t kMaxFreeTimesPerPurge = 1024;
  using ToBeFreedArray = std::array<uintptr_t, kMaxFreeTimesPerPurge>;

  // Inserts `unit` at a random position in `slots_` so the quarantine list
  // remains shuffled.
  PA_EXCLUDE_FROM_EXPLICIT_INSTANTIATION
  PA_ALWAYS_INLINE void RandomlyInsertIntoList(
      const Traits::QuarantineUnit& unit)
    requires kHasCapacityLimit
  PA_EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Dequarantines all entries held by this branch and releases `slots_`'s
  // backing buffer if its capacity exceeds `kMaxRetainedSlotsCapacity`.
  void PurgeAllInternal() PA_EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Try to dequarantine entries to satisfy below:
  //   branch_size_in_bytes_ <= target_size_in_bytes
  // When `kFullPurge` is true, `target_size_in_bytes` must be 0, all entries
  // are dequarantined, and `slots_`'s backing buffer is released if its
  // capacity exceeds `kMaxRetainedSlotsCapacity`.
  template <bool kFullPurge>
  PA_ALWAYS_INLINE void PurgeInternal(size_t target_size_in_bytes)
      PA_EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Publishes `unpublished_stats_` to `root_`.
  void PublishStats() PA_EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Releases `slots_`'s backing buffer back to `InternalAllocatorRoot()`.
  // Kept out-of-line so the cold shrink path does not bloat `PurgeInternal()`.
  PA_NOINLINE void ShrinkSlots() PA_EXCLUSIVE_LOCKS_REQUIRED(lock_);

  Traits::Allocator* const allocator_root_;
  Traits::AllocatorThreadCache* const tcache_;
  const Traits::ThreadId thread_id_;
  Root* root_;
  Lock lock_;

  struct EmptyRandom {};
  // Non-cryptographic random number generator (only used when
  // `kHasCapacityLimit` is true). Thread-unsafe so guarded by `lock_`.
  PA_NO_UNIQUE_ADDRESS
  std::conditional_t<kHasCapacityLimit,
                     base::InsecureRandomGenerator,
                     EmptyRandom>
      random_ PA_GUARDED_BY(lock_);

  bool enable_quarantine_ = false;
  bool pending_lazy_activation_ = false;
  bool leak_on_destruction_ = false;
  bool enable_task_controlled_purge_ = false;
  bool pause_in_between_tasks_ = false;
  bool exclude_non_ipc_tasks_ = false;
#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  std::atomic_bool being_destructed_ = false;
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)
  int task_nesting_depth_ = 0;
  bool is_outermost_task_mojo_ipc_ = false;

  uint16_t largest_bucket_index_ = BucketIndexLookup::kNumBuckets - 1;
  size_t zap_max_ = BucketIndexLookup::kMaxBucketSize;

  // When non-zero, this branch temporarily stops accepting incoming quarantine
  // requests.
  int pause_quarantine_ = 0;

  using QuarantineSlot = Traits::QuarantineSlot;
  // For AsanRawPtrServiceV2, `slots_` is required not to cause Asan memory
  // allocation and deallocation. So `slots_`'s allocator should be
  // `InternalAllocator` with `kNoMemoryToolOverride` flag.
  std::vector<QuarantineSlot, InternalAllocator<QuarantineSlot>> slots_
      PA_GUARDED_BY(lock_);
  size_t branch_size_in_bytes_ PA_GUARDED_BY(lock_) = 0;

  struct CapacityLimit {
    // Using `std::atomic` here so that other threads can update this value.
    std::atomic_size_t branch_capacity_in_bytes = 0;
    // See `SchedulerLoopQuarantineConfig::purge_headroom_percent`.
    uint8_t purge_headroom_percent = 0;
  };
  struct EmptyCapacityLimit {};
  PA_NO_UNIQUE_ADDRESS
  std::conditional_t<kHasCapacityLimit, CapacityLimit, EmptyCapacityLimit>
      capacity_limit_;

  // TODO(http://crbug.com/329027914): Implement stack scanning, to be performed
  // when this value is non-zero.
  //
  // Currently, a scanless purge is always performed. However, this value is
  // still used as a hint to determine safer purge timings for memory
  // optimization.
  uint32_t disallow_scanless_purge_ PA_GUARDED_BY(lock_) = 0;

  // Stats that are not published to `root_` yet. Updating the stats of `root_`
  // requires atomic read-modify-write operations on cache lines shared by all
  // the branches, which is costly when done for every quarantined entry.
  // Instead, stats are accumulated locally and published every
  // `kMaxUnpublishedCount` quarantined entries, and when the branch is fully
  // purged (e.g. at the end of a task). See `PublishStats()`.
  static constexpr size_t kMaxUnpublishedCount = 64;
  struct UnpublishedStats {
    size_t quarantined_count = 0;
    size_t quarantined_size_in_bytes = 0;
    size_t dequarantined_count = 0;
    size_t dequarantined_size_in_bytes = 0;
  };
  UnpublishedStats unpublished_stats_ PA_GUARDED_BY(lock_);
};

}  // namespace internal

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_H_
