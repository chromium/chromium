// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Hook-backed Scheduler-Loop Quarantine adapter for external allocators (such
// as ASan) that reuse the core quarantine logic from
// `scheduler_loop_quarantine.h` without coupling to `PartitionRoot` or
// `ThreadCache`.
//
// This header defines:
// - `SchedulerLoopQuarantineBranchHooks`: process-wide callback table for
//   branch lookup/creation, thread-ID queries, zapping, and freeing objects.
// - `internal::HookableQuarantineTraits`: traits adapter wiring the quarantine
//   templates to `SchedulerLoopQuarantineBranchHooks`.
// - `HookableSchedulerLoopQuarantineBranch` and
//   `HookableSchedulerLoopQuarantineRoot`: public aliases for the hook-backed
//   branch and root (`internal::QuarantineTarget::kMiracleObjects`).
//
// Scope: this header only provides the hook interface, traits, and template
// instantiations. Concrete hook implementations, per-thread branch storage and
// lifetime management, and scoped task/exclusion helpers belong in callers or
// `scheduler_loop_quarantine_support.h`.

#ifndef PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_HOOKABLE_H_
#define PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_HOOKABLE_H_

#include <cstddef>

#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/export_template.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/scheduler_loop_quarantine.h"

namespace partition_alloc {

// Callbacks that plug an external allocator into
// `HookableSchedulerLoopQuarantineBranch`.
//
// The active hook table is stored globally in an atomic pointer initialized to
// default no-op callbacks (`get_or_create` returns `nullptr`; `get_thread_id`
// and `get_current_thread_id` return `-1`):
// - `Get()` loads the active hook table with `memory_order_acquire` and
//   returns a const reference to it.
// - `IsInstalled()` returns whether a non-default hook table is currently
//   installed (loading with `memory_order_acquire`).
// - `Install()` stores the address of the passed struct globally with
//   `memory_order_release` until the next `Install()` or `Reset()`. All
//   callback fields must be non-null (enforced via `PA_CHECK`). Concurrent
//   `Install()`/`Reset()` calls are atomic (last write wins) without
//   additional serialization.
// - Neither `Install()` nor `Reset()` waits for in-flight callbacks on other
//   threads, and each dispatch loads the pointer independently. Callers retain
//   ownership and must keep the referenced struct immutable and alive until
//   after it is replaced and no thread may still access it (prefer static
//   storage duration).
// - All callback functions may be invoked concurrently from multiple threads
//   and must be thread-safe.
struct SchedulerLoopQuarantineBranchHooks {
  using GetOrCreateHook = void*(bool thread_bound,
                                internal::QuarantineTarget target);
  using GetThreadIdHook = int(void* tcache);
  using GetCurrentThreadIdHook = int();
  using ZapHook = void(void* allocator,
                       void* object,
                       size_t size,
                       size_t zap_max);
  using FreeObjectHook = void(void* allocator, void* object);

  GetOrCreateHook* get_or_create;
  GetThreadIdHook* get_thread_id;
  GetCurrentThreadIdHook* get_current_thread_id;
  ZapHook* zap;
  FreeObjectHook* free_object;

  PA_COMPONENT_EXPORT(PARTITION_ALLOC)
  static const SchedulerLoopQuarantineBranchHooks& Get();
  PA_COMPONENT_EXPORT(PARTITION_ALLOC)
  static void Install(const SchedulerLoopQuarantineBranchHooks&);
  PA_COMPONENT_EXPORT(PARTITION_ALLOC) static void Reset();

  PA_COMPONENT_EXPORT(PARTITION_ALLOC)
  static bool IsInstalled();
};

namespace internal {

// Traits adapting `SchedulerLoopQuarantineBranch` and
// `SchedulerLoopQuarantineRoot` to external allocators via
// `SchedulerLoopQuarantineBranchHooks`. Uses opaque `void*` handles for
// `Allocator` and `AllocatorThreadCache`, disables `PartitionRoot`-specific
// checks, and routes branch lookup, thread-ID queries, zapping, and frees
// through the installed hook table instead of `PartitionRoot`/`ThreadCache`.
struct HookableQuarantineTraits {
  static constexpr bool kEnablePartitionRootChecks = false;
  static constexpr size_t kNumExclusions = 1;

  using AllocatorThreadCache = void;
  using Allocator = void;

  // TODO(crbug.com/597153267): refactor code to use the same code as
  // `LazyBatchFreeQueue`.
  template <QuarantineTarget target>
  class LazyBatchFreeQueue;
  template <QuarantineTarget target>
  using BatchFreeQueue = LazyBatchFreeQueue<target>;

  // TODO(crbug.com/597153267): refactor code to move `BatchFreeQueueSize` to
  // make it easier to share the value with other Traits.
  static constexpr size_t kBatchFreeQueueSize = 16u;

  // Lightweight descriptor of an external allocation (`ptr` and byte `size`)
  // passed into and stored by a hook-backed quarantine branch (also aliased as
  // `QuarantineSlot`). Maps `size` to PartitionAlloc bucket indices for size
  // checks.
  struct QuarantineUnit {
    void* ptr = nullptr;
    size_t size = 0u;

    QuarantineUnit() = default;
    QuarantineUnit(void* ptr, size_t size) : ptr(ptr), size(size) {}

    PA_ALWAYS_INLINE size_t slot_size() const { return size; }
    // Note: `bucket_index()` is used to emulate PartitionAlloc bucket index to
    // compare `largest_bucket_index_`. `SchedulerLoopQuarantineBranch` uses
    // `largest_bucket_index_` to limit the size of objects to be quarantined
    // instead of `largest_bucket_size_` or something. If the given object's
    // `bucket_index()` is larger than the `largest_bucket_index_`, the object
    // will not be quarantined. The object will be immediately freed.
    PA_ALWAYS_INLINE size_t bucket_index() const {
      return BucketIndexLookup::GetIndexForDenserBuckets(size);
    }

    // Note: `ToObject()` returns the same value as `ptr`.
    PA_ALWAYS_INLINE void* ToObject() const { return ptr; }
  };

  using QuarantineSlot = QuarantineUnit;

  // TODO(crbug.com/597153267): refactor code to remove unused `CacheFillPolicy`
  // from hookable.
  enum class CacheFillPolicy {
    kCapAtHalfLimit,
    kClearOnOverflow,
  };

  // Note: use `int` to use Asan internal thread id.
  using ThreadId = int;
  static constexpr ThreadId kInvalidThreadId = -1;

  // `AllocatorInterface` converts requests into `Allocator` commands.
  struct AllocatorInterface {
    template <bool thread_bound>
    PA_NOINLINE static void Free(Allocator* allocator,
                                 QuarantineUnit unit,
                                 AllocatorThreadCache* tcache);
    PA_ALWAYS_INLINE static void Zap(Allocator* allocator,
                                     QuarantineUnit unit,
                                     size_t zap_max);
    PA_ALWAYS_INLINE static bool CompareSlotWithObject(QuarantineSlot slot,
                                                       const void* object);
    PA_ALWAYS_INLINE static ThreadId GetThreadId(Allocator* allocator,
                                                 AllocatorThreadCache* tcache);
#if !PA_BUILDFLAG(IS_POSIX)
    PA_COMPONENT_EXPORT(PARTITION_ALLOC) static ThreadId CurrentThreadId();
#endif

    template <bool thread_bound, QuarantineTarget quarantine_target>
    PA_ALWAYS_INLINE static SchedulerLoopQuarantineBranch<
        thread_bound,
        quarantine_target,
        HookableQuarantineTraits>* GetBranch();

    template <bool thread_bound,
              QuarantineTarget quarantine_target,
              CacheFillPolicy fill_policy,
              typename QueueType>
    PA_ALWAYS_INLINE static void ReleaseDequarantinedSlot(
        Allocator* root,
        QuarantineUnit unit,
        QueueType& queue,
        AllocatorThreadCache* tcache);

    PA_ALWAYS_INLINE static bool IsValidThreadCache(
        Allocator* allocator,
        AllocatorThreadCache* tcache);
  };
};

extern template class PA_EXPORT_TEMPLATE_DECLARE(
    PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<true,
                                  QuarantineTarget::kMiracleObjects,
                                  HookableQuarantineTraits>;

}  // namespace internal

// Scheduler-loop quarantine branch (thread-bound when `thread_bound` is true,
// otherwise shared across threads) backed by
// `SchedulerLoopQuarantineBranchHooks`. Callers should name this alias rather
// than the underlying `internal::` instantiation and must not rely on the two
// types remaining identical, as the target and traits are implementation
// details subject to change.
template <bool thread_bound>
using HookableSchedulerLoopQuarantineBranch =
    internal::SchedulerLoopQuarantineBranch<
        thread_bound,
        internal::QuarantineTarget::kMiracleObjects,
        internal::HookableQuarantineTraits>;

// Quarantine root passed when configuring
// `HookableSchedulerLoopQuarantineBranch` instances backed by
// `SchedulerLoopQuarantineBranchHooks`. Callers should name this alias rather
// than the underlying `internal::` instantiation and must not rely on the two
// types remaining identical, as the traits type is an implementation detail
// subject to change.
using HookableSchedulerLoopQuarantineRoot =
    internal::SchedulerLoopQuarantineRoot<internal::HookableQuarantineTraits>;

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_HOOKABLE_H_
