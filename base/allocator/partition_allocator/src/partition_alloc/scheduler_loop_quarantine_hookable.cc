// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#include "partition_alloc/scheduler_loop_quarantine_hookable.h"
// clang-format on

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>

#include "partition_alloc/internal_allocator.h"
#include "partition_alloc/partition_alloc-inl.h"
#include "partition_alloc/partition_alloc_check.h"

namespace partition_alloc {

namespace {

void* DefaultGetOrCreateHook(bool thread_bound,
                             internal::QuarantineTarget target) {
  return nullptr;
}
internal::HookableQuarantineTraits::ThreadId DefaultGetThreadIdHook(
    void* /*tcache*/) {
  return internal::HookableQuarantineTraits::kInvalidThreadId;
}
internal::HookableQuarantineTraits::ThreadId DefaultGetCurrentThreadIdHook() {
  return internal::HookableQuarantineTraits::kInvalidThreadId;
}
void DefaultZapHook(void* allocator,
                    void* object,
                    size_t size,
                    size_t zap_max) {}
void DefaultFreeObjectHook(void* allocator, void* object) {}

constexpr SchedulerLoopQuarantineBranchHooks g_default_hooks = {
    DefaultGetOrCreateHook,        DefaultGetThreadIdHook,
    DefaultGetCurrentThreadIdHook, DefaultZapHook,
    DefaultFreeObjectHook,
};

constinit std::atomic<const SchedulerLoopQuarantineBranchHooks*> g_hooks{
    &g_default_hooks};

}  // namespace

// static
const SchedulerLoopQuarantineBranchHooks&
SchedulerLoopQuarantineBranchHooks::Get() {
  return *g_hooks.load(std::memory_order_acquire);
}

// static
void SchedulerLoopQuarantineBranchHooks::Install(
    const SchedulerLoopQuarantineBranchHooks& hooks) {
  PA_CHECK(hooks.get_or_create);
  PA_CHECK(hooks.get_thread_id);
  PA_DCHECK(hooks.get_current_thread_id);
  PA_CHECK(hooks.zap);
  PA_CHECK(hooks.free_object);
  g_hooks.store(&hooks, std::memory_order_release);
}

// static
void SchedulerLoopQuarantineBranchHooks::Reset() {
  Install(g_default_hooks);
}

// static
bool SchedulerLoopQuarantineBranchHooks::IsInstalled() {
  return &SchedulerLoopQuarantineBranchHooks::Get() != &g_default_hooks;
}

namespace internal {

namespace {
// Utility class to process batched-free operation.
class BatchFreeQueueInternal {
 public:
  constexpr static size_t kQueueSize =
      HookableQuarantineTraits::kBatchFreeQueueSize;

  PA_ALWAYS_INLINE explicit BatchFreeQueueInternal(
      HookableQuarantineTraits::Allocator* root)
      : root_(root) {}
  PA_ALWAYS_INLINE ~BatchFreeQueueInternal() {
    if (size_) {
      Purge();
    }
  }

  PA_ALWAYS_INLINE void Queue(void* slot_start) {
    Entry& entry = queue_[size_];
    ++size_;

    entry = {
        .slot_start = slot_start,
    };

    if (size_ == kQueueSize) [[unlikely]] {
      Purge();
    }
  }

  PA_NOINLINE void Purge();

 private:
  struct Entry {
    void* slot_start;
  };

  HookableQuarantineTraits::Allocator* const root_;
  size_t size_ = 0;

  std::array<Entry, kQueueSize> queue_;
};

PA_NOINLINE void BatchFreeQueueInternal::Purge() {
  if (!size_) {
    return;
  }

  const SchedulerLoopQuarantineBranchHooks& hook =
      SchedulerLoopQuarantineBranchHooks::Get();
  do {
    --size_;
    Entry& entry = queue_[size_];
    hook.free_object(root_, entry.slot_start);
  } while (size_);
}

}  // namespace

// Wraps a `BatchFreeQueue` and constructs it on first use, as constructing it
// zero-initializes its storage. It is only needed for the entries that the
// thread cache doesn't take: all entries of a global branch, and entries larger
// than the thread cache's size limit for a thread-bound branch.
template <QuarantineTarget quarantine_target>
class HookableQuarantineTraits::LazyBatchFreeQueue {
 public:
  PA_ALWAYS_INLINE explicit LazyBatchFreeQueue(
      HookableQuarantineTraits::Allocator* root)
      : root_(root) {}

  PA_ALWAYS_INLINE void Queue(void* slot_start) {
    BatchFreeQueueInternal& queue =
        queue_.has_value() ? *queue_ : EmplaceSlow();
    queue.Queue(slot_start);
  }

 private:
  PA_NOINLINE BatchFreeQueueInternal& EmplaceSlow() {
    return queue_.emplace(root_);
  }

  HookableQuarantineTraits::Allocator* const root_;
  std::optional<BatchFreeQueueInternal> queue_;
};

template <bool thread_bound>
PA_NOINLINE void HookableQuarantineTraits::AllocatorInterface::Free(
    HookableQuarantineTraits::Allocator* allocator,
    HookableQuarantineTraits::QuarantineUnit unit,
    [[maybe_unused]] HookableQuarantineTraits::AllocatorThreadCache* tcache) {
  const SchedulerLoopQuarantineBranchHooks& hook =
      SchedulerLoopQuarantineBranchHooks::Get();
  hook.free_object(allocator, unit.ptr);
}

PA_ALWAYS_INLINE void HookableQuarantineTraits::AllocatorInterface::Zap(
    HookableQuarantineTraits::Allocator* allocator,
    HookableQuarantineTraits::QuarantineUnit unit,
    size_t zap_max) {
  const SchedulerLoopQuarantineBranchHooks& hook =
      SchedulerLoopQuarantineBranchHooks::Get();
  hook.zap(allocator, unit.ptr, unit.size, zap_max);
}

PA_ALWAYS_INLINE bool
HookableQuarantineTraits::AllocatorInterface::CompareSlotWithObject(
    QuarantineSlot slot,
    const void* object) {
  return object == slot.ptr;
}

PA_ALWAYS_INLINE HookableQuarantineTraits::ThreadId
HookableQuarantineTraits::AllocatorInterface::GetThreadId(
    HookableQuarantineTraits::Allocator* allocator,
    HookableQuarantineTraits::AllocatorThreadCache* tcache) {
  const SchedulerLoopQuarantineBranchHooks& hook =
      SchedulerLoopQuarantineBranchHooks::Get();
  return hook.get_thread_id(tcache);
}

#if !PA_BUILDFLAG(IS_POSIX)
HookableQuarantineTraits::ThreadId
HookableQuarantineTraits::AllocatorInterface::CurrentThreadId() {
  const SchedulerLoopQuarantineBranchHooks& hook =
      SchedulerLoopQuarantineBranchHooks::Get();
  return hook.get_current_thread_id();
}
#endif

template <bool thread_bound,
          QuarantineTarget quarantine_target,
          HookableQuarantineTraits::CacheFillPolicy fill_policy,
          typename QueueType>
PA_ALWAYS_INLINE void
HookableQuarantineTraits::AllocatorInterface::ReleaseDequarantinedSlot(
    HookableQuarantineTraits::Allocator* root,
    HookableQuarantineTraits::QuarantineUnit unit,
    QueueType& queue,
    HookableQuarantineTraits::AllocatorThreadCache* tcache) {
  queue.Queue(unit.ptr);
}

PA_ALWAYS_INLINE bool
HookableQuarantineTraits::AllocatorInterface::IsValidThreadCache(
    [[maybe_unused]] Allocator* allocator,
    [[maybe_unused]] AllocatorThreadCache* tcache) {
  return true;
}

template <bool thread_bound, QuarantineTarget quarantine_target>
PA_ALWAYS_INLINE SchedulerLoopQuarantineBranch<thread_bound,
                                               quarantine_target,
                                               HookableQuarantineTraits>*
HookableQuarantineTraits::AllocatorInterface::GetBranch() {
  // Invoke hook to obtain instance with `thread_bound`, `quarantine_target`.
  // `GetOrCreateHook()` needs to do the followings:
  // - if the client doesn't have any `SchedulerLoopQuarantineBranch`,
  //   1. create `SchedulerLoopQuarantineBranch` instance
  //   2. store the instance (e.g. use `pthread_setspecific()`), and
  //   3. return the instance.
  // - if the client has already created an instance,
  //   1. obtain the instance and return it.
  // The client needs to maintain the lifecycle of
  // `SchedulerLoopQuarantineBranch`.
  const SchedulerLoopQuarantineBranchHooks& hook =
      SchedulerLoopQuarantineBranchHooks::Get();
  return reinterpret_cast<SchedulerLoopQuarantineBranch<
      thread_bound, quarantine_target, HookableQuarantineTraits>*>(
      hook.get_or_create(thread_bound, quarantine_target));
}

}  // namespace internal
}  // namespace partition_alloc

// Include the template of `SchedulerLoopQuarantine`.
#include "partition_alloc/scheduler_loop_quarantine_cc.inc"

namespace partition_alloc::internal {

template class PA_EXPORT_TEMPLATE_DEFINE(PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<true,
                                  QuarantineTarget::kMiracleObjects,
                                  HookableQuarantineTraits>;

}  // namespace partition_alloc::internal
