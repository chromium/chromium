// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#include "partition_alloc/scheduler_loop_quarantine.h"
// clang-format on

#include <algorithm>
#include <atomic>
#include <optional>

#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_public_constants.h"

namespace partition_alloc::internal {

namespace {

// Utility classes to lock only if a condition is met.
template <bool thread_bound>
using ScopedGuardIfNeeded =
    std::conditional_t<thread_bound, FakeScopedGuard, ScopedGuard>;

// When set to `true`, all the branches stop purging. It helps to reduce
// shutdown hangs.
// TODO(crbug.com/597153267): refactor SchedulerLoopQuarantineBranch not to
// make `g_no_purge` copy per each TU.
std::atomic_bool g_no_purge = false;

}  // namespace

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    SchedulerLoopQuarantineBranch(Traits::Allocator* allocator_root,
                                  Traits::AllocatorThreadCache* tcache)
    : allocator_root_(allocator_root),
      tcache_(tcache),
      thread_id_(
          Traits::AllocatorInterface::GetThreadId(allocator_root, tcache)) {
  PA_CHECK(allocator_root);
  if constexpr (Traits::kEnablePartitionRootChecks) {
    if constexpr (kThreadBound) {
      PA_CHECK(tcache_);
    } else {
      PA_CHECK(!tcache_);
    }
  }
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    ~SchedulerLoopQuarantineBranch() {
  Destroy();
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    Configure(SchedulerLoopQuarantineRoot<Traits>& root,
              const SchedulerLoopQuarantineConfig& config) {
  // Note the Quarantine could be paused here because scoped-opt outs are not
  // aware of the feature being enabled or disabled.
  PA_CHECK(allocator_root_ == root.allocator_root_);
  if constexpr (kThreadBound) {
    if constexpr (Traits::kEnablePartitionRootChecks) {
      // TODO(crbug.com/586707590): Correct this PA_DCHECK for tests that fork
      // and change tid.
#if !PA_BUILDFLAG(IS_POSIX)
      PA_DCHECK(tcache_->thread_id() ==
                internal::base::PlatformThread::CurrentId());
#endif  // !PA_BUILDFLAG(IS_POSIX)
      PA_CHECK(tcache_->GetRoot() == root.allocator_root_);
    }
  }

  ScopedGuardIfNeeded<kThreadBound> guard(lock_);

  if (enable_quarantine_) {
    // Already enabled, explicitly purging an existing instance.
    PurgeAllInternal();
    PA_CHECK(slots_.empty());
    slots_.shrink_to_fit();
  }

  root_ = &root;
  if constexpr (kThreadBound) {
    if (config.enable_quarantine && config.activate_lazily) {
      enable_quarantine_ = false;
      pending_lazy_activation_ = true;
    } else {
      enable_quarantine_ = config.enable_quarantine;
      pending_lazy_activation_ = false;
    }
  } else {
    // `activate_lazily` is only supported on thread-bound branches; silently
    // ignored here.
    enable_quarantine_ = config.enable_quarantine;
  }
  zap_max_ = config.zap_max;
  leak_on_destruction_ = config.leak_on_destruction;
  if constexpr (kHasCapacityLimit) {
    capacity_limit_.branch_capacity_in_bytes.store(
        config.branch_capacity_in_bytes, std::memory_order_relaxed);
    capacity_limit_.purge_headroom_percent = static_cast<uint8_t>(
        std::min(config.purge_headroom_percent, kMaxPurgeHeadroomPercent));
  }
  bool old_pause_in_between_tasks = pause_in_between_tasks_;
  bool old_purge_control_enabled =
      enable_task_controlled_purge_ || pause_in_between_tasks_;

  enable_task_controlled_purge_ = config.enable_task_controlled_purge;
  pause_in_between_tasks_ = config.pause_in_between_tasks;

  bool new_purge_control_enabled =
      enable_task_controlled_purge_ || pause_in_between_tasks_;

  if constexpr (kThreadBound) {
    if (task_nesting_depth_ > 0) {
      if (new_purge_control_enabled && !old_purge_control_enabled) {
        for (int i = 0; i < task_nesting_depth_; ++i) {
          DisallowScanlessPurge();
        }
      } else if (!new_purge_control_enabled && old_purge_control_enabled) {
        for (int i = 0; i < task_nesting_depth_; ++i) {
          AllowScanlessPurge();
        }
      }
    } else {
      if (pause_in_between_tasks_ && !old_pause_in_between_tasks) {
        // Transition false -> true: pause quarantine.
        ++pause_quarantine_;
      } else if (!pause_in_between_tasks_ && old_pause_in_between_tasks) {
        // Transition true -> false: un-pause quarantine.
        PA_CHECK(pause_quarantine_ > 0);
        --pause_quarantine_;
      }
    }
  }

  // This bucket index can be invalid if "Neutral" distribution is in use,
  // but value here is only for comparison and should be safe.
  largest_bucket_index_ =
      BucketIndexLookup::GetIndexForDenserBuckets(config.max_quarantine_size);
  // Ensure that we haven't selected the Sentinel Bucket Index.
  PA_CHECK(largest_bucket_index_ < BucketIndexLookup::kNumBuckets);
  if constexpr (Traits::kEnablePartitionRootChecks) {
    static_assert(BucketIndexLookup::kNumBuckets <=
                  PartitionRoot::kSentinelBucketIndex);
  }
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
bool SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    IsQuarantinedForTesting(void* object) {
  ScopedGuardIfNeeded<kThreadBound> guard(lock_);
  for (const auto& slot : slots_) {
    if (Traits::AllocatorInterface::CompareSlotWithObject(slot, object)) {
      return true;
    }
  }
  return false;
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
bool SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    IsQuarantineTarget(internal::BucketSizeDetails size_details) const {
  if (!IsActive()) [[unlikely]] {
    return false;
  }
  if (size_details.slot_size() > BucketIndexLookup::kMaxBucketSize ||
      largest_bucket_index_ < size_details.bucket_index()) [[unlikely]] {
    return false;
  }
  if constexpr (kHasCapacityLimit) {
    const size_t slot_size = size_details.slot_size();
    const size_t capacity_in_bytes = GetCapacityInBytes();
    if (capacity_in_bytes < slot_size) [[unlikely]] {
      return false;
    }
  }
  return true;
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    Purge() {
  ScopedGuardIfNeeded<kThreadBound> guard(lock_);
  PurgeAllInternal();
  slots_.shrink_to_fit();
  PA_DCHECK(slots_.capacity() == 0);
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    Destroy() {
#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  being_destructed_ = true;
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)
  if (!leak_on_destruction_) {
    Purge();
  }
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    Quarantine(Traits::QuarantineUnit unit) {
#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  PA_DCHECK(!being_destructed_);
  if constexpr (kThreadBound && Traits::kEnablePartitionRootChecks) {
    PA_DCHECK(Traits::AllocatorInterface::IsValidThreadCache(allocator_root_,
                                                             tcache_));
  }
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)
  if constexpr (!Traits::kEnablePartitionRootChecks) {
    // Note: Not to quarantine 0-byte memory regions.
    if (unit.slot_size() == 0) [[unlikely]] {
      return Traits::AllocatorInterface::template Free<kThreadBound>(
          allocator_root_, unit, tcache_);
    }
  }
  if (!IsActive() || unit.slot_size() > BucketIndexLookup::kMaxBucketSize ||
      largest_bucket_index_ < unit.bucket_index()) [[unlikely]] {
    // Quarantine is disabled/paused, or the allocation is direct-mapped or
    // larger than `largest_bucket_index_`.
    return Traits::AllocatorInterface::template Free<kThreadBound>(
        allocator_root_, unit, tcache_);
  }
  if constexpr (Traits::kEnablePartitionRootChecks) {
    PA_DCHECK(!allocator_root_->IsDirectMapped(unit.slot_span));
    PA_DCHECK(
        unit.slot_span->bucket >= &allocator_root_->buckets_[0] &&
        unit.slot_span->bucket <=
            PA_UNSAFE_TODO(&allocator_root_->buckets_[largest_bucket_index_]));
  }

  const size_t slot_size = unit.slot_size();
  auto update_stats_and_zap = [&]() PA_EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    branch_size_in_bytes_ += slot_size;
    ++unpublished_stats_.quarantined_count;
    unpublished_stats_.quarantined_size_in_bytes += slot_size;
    if (unpublished_stats_.quarantined_count >= kMaxUnpublishedCount)
        [[unlikely]] {
      PublishStats();
    }

    Traits::AllocatorInterface::Zap(allocator_root_, unit, zap_max_);
  };

  if constexpr (!kHasCapacityLimit) {
    ScopedGuardIfNeeded<kThreadBound> guard(lock_);
    slots_.emplace_back(unit);
    update_stats_and_zap();
    return;
  } else {
    const size_t capacity_in_bytes =
        capacity_limit_.branch_capacity_in_bytes.load(
            std::memory_order_relaxed);
    if (capacity_in_bytes < slot_size) [[unlikely]] {
      // Even if this branch dequarantines all entries held by it, this entry
      // cannot fit within the capacity.
      root_->quarantine_miss_count_.fetch_add(1u, std::memory_order_relaxed);
      return Traits::AllocatorInterface::template Free<kThreadBound>(
          allocator_root_, unit, tcache_);
    }

    ScopedGuardIfNeeded<kThreadBound> guard(lock_);

    // Dequarantine some entries as required.
    size_t target_size_in_bytes = capacity_in_bytes - slot_size;
    if (capacity_limit_.purge_headroom_percent &&
        branch_size_in_bytes_ > target_size_in_bytes) {
      // The branch is full: make room for subsequent entries as well, so that
      // the next quarantined entries don't each need to dequarantine entries.
      const size_t headroom_in_bytes =
          capacity_in_bytes / 100 * capacity_limit_.purge_headroom_percent;
      target_size_in_bytes -= std::min(target_size_in_bytes, headroom_in_bytes);
    }
    PurgeInternal</*kFullPurge=*/false>(target_size_in_bytes);

    RandomlyInsertIntoList(unit);
    update_stats_and_zap();
  }
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
PA_ALWAYS_INLINE void
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    RandomlyInsertIntoList(const Traits::QuarantineUnit& unit)
  requires kHasCapacityLimit
{
  // Put the entry onto the list and swap it with a randomly chosen slot so
  // that the quarantine list remains shuffled. This is not uniformly random,
  // but sufficiently random.
  //
  // The simpler formulation:
  //   slots_.push_back({
  //       .slot_start = slot_start,
  //       .bucket_index = size_details.bucket_index(),
  //   });
  //   const size_t random_index = random_.RandUint32() % slots_.size();
  //   std::swap(slots_[random_index], slots_.back());
  // has two inefficiencies in PGO + ThinLTO builds (x86_64):
  // 1. `% slots_.size()` emits a 64-bit hardware division (`divq`) because
  //    `slots_.size()` is only known at runtime.
  // 2. `std::swap(slots_[random_index], slots_.back())` copies
  //    `slots_[random_index]` to a temporary variable on the stack, and reads
  //    `slots_.back()` back from memory (as a single 16-byte load) right
  //    after `push_back()` wrote it (as two 8-byte stores), instead of
  //    reusing `slot_start` and `bucket_index` from CPU registers:
  //      xorl    %edx, %edx
  //      divq    %rsi                   # %rdx = RandUint32() % slots_.size()
  //      shlq    $0x4, %rdx
  //      shlq    $0x4, %rsi
  //      movups  (%rcx,%rdx), %xmm0     # read slots_[random_index] (16B)
  //      movaps  %xmm0, -0x180(%rbp)    # write temp to stack (16B)
  //      movups  -0x10(%rcx,%rsi), %xmm0  # re-read slots_.back() from memory
  //      movups  %xmm0, (%rcx,%rdx)     # slots_[random_index] = slots_.back()
  //      movaps  -0x180(%rbp), %xmm0    # read temp from stack (16B)
  //      movups  %xmm0, -0x10(%rcx,%rsi)  # slots_.back() = temp
  //
  // Instead:
  // 1. Append an empty slot (`slots_.push_back({})`), since it will be
  //    overwritten immediately below.
  // 2. Map the 32-bit random number into `[0, slots_.size())` using a 64-bit
  //    multiply and shift (`imulq` + `shrq`, no division; see Lemire, "Fast
  //    Random Integer Generation in an Interval",
  //    https://arxiv.org/abs/1805.10941).
  // 3. Copy `random_slot` (`slots_[random_index]`) to `slots_.back()`, and
  //    write `{slot_start, bucket_index}` directly into `random_slot`:
  //      imulq   %r14, %rsi               # %rsi = RandUint32() * slots_.size()
  //      shrq    $0x20, %rsi              # %rsi = random_index
  //      cmpq    %rdx, %rsi               # bounds check: random_index < size()
  //      movq    -0x40(%rbp), %rbx
  //      jae     0x37625b
  //      shlq    $0x4, %rsi               # %rsi = random_index * 16
  //      movups  (%rax,%rsi), %xmm0       # read random_slot (16B)
  //      movups  %xmm0, -0x10(%rax,%rcx)  # slots_.back() = random_slot (16B)
  //      movq    %rbx, (%rax,%rsi)        # random_slot.slot_start
  //      movq    %r13, 0x8(%rax,%rsi)     # random_slot.bucket_index
  slots_.push_back({});
  const size_t random_index =
      (static_cast<uint64_t>(random_.RandUint32()) * slots_.size()) >> 32;
  QuarantineSlot& random_slot = slots_[random_index];
  slots_.back() = random_slot;
  random_slot = QuarantineSlot(unit);
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    PurgeAllInternal() {
  PurgeInternal</*kFullPurge=*/true>(0);
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
template <bool kFullPurge>
PA_ALWAYS_INLINE void
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    PurgeInternal(size_t target_size_in_bytes) {
  if constexpr (kFullPurge) {
    PA_DCHECK(target_size_in_bytes == 0);
  }
  if (g_no_purge.load(std::memory_order_relaxed)) {
    return;
  }

  // This is the common case when called from `Quarantine()` while the branch
  // is not full, or at the end of a task that didn't quarantine anything.
  if constexpr (kFullPurge) {
    if (branch_size_in_bytes_ == 0) {
      // A full purge (e.g. at the end of a task) is a good time to publish
      // stats.
      PublishStats();
      return;
    }
  } else {
    if (branch_size_in_bytes_ <= target_size_in_bytes) {
      return;
    }
  }

  size_t freed_count = 0;
  size_t freed_size_in_bytes = 0;

  // Releasing a slot typically writes to its first bytes, which may have left
  // the CPU cache during the task. A full purge releases all slots, so it
  // prefetches the slot that it releases this many iterations later.
  constexpr size_t kPrefetchDistance = 16;

  auto dequarantine_loop =
      [&]<Traits::CacheFillPolicy fill_policy, typename QueueType>(
          QueueType& queue) PA_EXCLUSIVE_LOCKS_REQUIRED(lock_) {
        const size_t final_target_size =
            kFullPurge ? size_t{0} : target_size_in_bytes;
        while (final_target_size < branch_size_in_bytes_) {
          PA_DCHECK(!slots_.empty());

          // When capacity-limited, quarantined entries are shuffled so picking
          // the last entry is equivalent to picking a random entry.
          typename Traits::QuarantineUnit unit(slots_.back());

          // Take the entry off the list before releasing it, so that anything
          // the release runs that re-enters `PurgeInternal()` finds neither
          // this entry nor its bytes.
          slots_.pop_back();
          // TODO(crbug.com/597153267): Refactor the code and use the
          // PA_PREFETCH_FOR_WRITE via AllocatorInterface.
          if constexpr (kFullPurge) {
            if (slots_.size() >= kPrefetchDistance) {
              PA_PREFETCH_FOR_WRITE(
                  slots_[slots_.size() - kPrefetchDistance].ToObject());
            }
          }
          ++freed_count;
          PA_DCHECK(unit.slot_size() > 0);
          freed_size_in_bytes += unit.slot_size();
          branch_size_in_bytes_ -= unit.slot_size();

          if constexpr (kThreadBound) {
#if PA_BUILDFLAG(DCHECKS_ARE_ON)
            // Unless during its destruction, we can assume ThreadCache is
            // valid because this branch is embedded inside ThreadCache.
            PA_DCHECK(being_destructed_ ||
                      Traits::AllocatorInterface::IsValidThreadCache(
                          allocator_root_, tcache_));
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)
          }

          Traits::AllocatorInterface::template ReleaseDequarantinedSlot<
              kThreadBound, quarantine_target, fill_policy>(
              allocator_root_, unit, queue, tcache_);
        }
      };

  {
    // Suppress `-ftrivial-auto-var-init` pattern-filling of the inactive
    // `std::optional` storage inside `BatchFreeQueue` (`LazyBatchFreeQueue`).
    // Without this, the compiler emits an unconditional `memset` (280 bytes on
    // 64-bit) on every purge even when `ThreadCache` absorbs all freed slots
    // and the inner queue is never emplaced. Explicitly initialized members
    // (`root_` and `std::optional`'s engaged flag) are unaffected, and entries
    // are only read after being written in `Queue()`.
    PA_STACK_UNINITIALIZED
    typename Traits::template BatchFreeQueue<quarantine_target> queue(
        allocator_root_);
    // During a bulk full purge (e.g. end-of-task), once `ThreadCache` buckets
    // already hold at least half their limit, bypass `ThreadCache` insertion
    // and batch-free the remaining cold slots directly through
    // `BatchFreeQueue`. This avoids repeatedly overflowing buckets, walking
    // freelists in `ClearBucket()`, and evicting warm cached slots, while
    // keeping single-slot/small purges on the lock-free `ThreadCache` path.
    if constexpr (kFullPurge && kThreadBound &&
                  quarantine_target == QuarantineTarget::kMiracleObjects) {
      if (slots_.size() >= Traits::kBatchFreeQueueSize) {
        dequarantine_loop
            .template operator()<Traits::CacheFillPolicy::kCapAtHalfLimit>(
                queue);
      } else {
        dequarantine_loop
            .template operator()<Traits::CacheFillPolicy::kClearOnOverflow>(
                queue);
      }
    } else {
      dequarantine_loop.template
      operator()<Traits::CacheFillPolicy::kClearOnOverflow>(queue);
    }
  }

  unpublished_stats_.dequarantined_count += freed_count;
  unpublished_stats_.dequarantined_size_in_bytes += freed_size_in_bytes;
  if constexpr (kFullPurge) {
    PublishStats();
    if (slots_.capacity() > kMaxRetainedSlotsCapacity) [[unlikely]] {
      ShrinkSlots();
    }
  }
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
PA_NOINLINE void
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    ShrinkSlots() {
  PA_CHECK(slots_.empty());
  decltype(slots_)().swap(slots_);
  PA_DCHECK(slots_.capacity() == 0);
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    PublishStats() {
  UnpublishedStats& stats = unpublished_stats_;
  if (!stats.quarantined_count && !stats.dequarantined_count) {
    return;
  }
  // The difference wraps around if more entries were dequarantined than
  // quarantined since the last publication, which is fine: unsigned arithmetic
  // is modular, and the final values are non-negative.
  root_->count_.fetch_add(stats.quarantined_count - stats.dequarantined_count,
                          std::memory_order_relaxed);
  root_->size_in_bytes_.fetch_add(
      stats.quarantined_size_in_bytes - stats.dequarantined_size_in_bytes,
      std::memory_order_relaxed);
  root_->cumulative_count_.fetch_add(stats.quarantined_count,
                                     std::memory_order_relaxed);
  root_->cumulative_size_in_bytes_.fetch_add(stats.quarantined_size_in_bytes,
                                             std::memory_order_relaxed);
  stats = UnpublishedStats();
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    PublishStatsForTesting() {
  ScopedGuardIfNeeded<kThreadBound> guard(lock_);
  PublishStats();
}

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
size_t SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    GetSlotsCapacityForTesting() {
  ScopedGuardIfNeeded<kThreadBound> guard(lock_);
  return slots_.capacity();
}

// static
template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
void SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::
    DangerouslyDisablePurge() {
  g_no_purge.store(true, std::memory_order_relaxed);
}

// static
template <bool thread_bound,
          QuarantineTarget quarantine_target,
          typename Traits>
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>*
SchedulerLoopQuarantineBranch<thread_bound, quarantine_target, Traits>::Get() {
  return Traits::AllocatorInterface::template GetBranch<thread_bound,
                                                        quarantine_target>();
}

}  // namespace partition_alloc::internal
