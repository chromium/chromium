// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/scheduler_loop_quarantine_hookable_for_testing.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "partition_alloc/internal/partition_root_internal.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_hooks.h"
#include "partition_alloc/partition_root.h"
#include "partition_alloc/partition_tls.h"
#include "partition_alloc/slot_start.h"

namespace partition_alloc {

namespace {

constinit internal::PartitionTlsKey g_tls_key_for_testing =
    internal::kInvalidTlsKey;

constinit HookableSchedulerLoopQuarantineRoot* g_allocator_root_for_testing =
    nullptr;
constinit internal::SchedulerLoopQuarantineConfig g_thread_bounded_config;

template <typename Trait>
Trait::QuarantineUnit ToQuarantineUnit(PartitionRoot* root, void* object);

template <>
internal::HookableQuarantineTraits::QuarantineUnit
ToQuarantineUnit<internal::HookableQuarantineTraits>(PartitionRoot* root,
                                                     void* object) {
  SlotStart slot_start = SlotStart::Unchecked(object);
  auto* slot_span =
      internal::SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root);
  size_t size = root->GetSlotUsableSize(slot_span);
  return {object, size};
}

// Hooks for HookableSchedulerLoopQuarantineBranch
void* GetOrCreateHookableQuarantineBranch(bool thread_bound,
                                          internal::QuarantineTarget target) {
  if (!thread_bound || target != internal::QuarantineTarget::kMiracleObjects) {
    return nullptr;
  }

  PA_CHECK(g_tls_key_for_testing != internal::kInvalidTlsKey);
  void* branch = internal::PartitionTlsGet(g_tls_key_for_testing);
  if (branch) {
    return reinterpret_cast<HookableSchedulerLoopQuarantineBranch<true>*>(
        branch);
  }

  auto* new_branch = new HookableSchedulerLoopQuarantineBranch<true>(
      g_allocator_root_for_testing->GetAllocatorRoot(), nullptr);
  new_branch->Configure(*g_allocator_root_for_testing, g_thread_bounded_config);
  internal::PartitionTlsSet(g_tls_key_for_testing, new_branch);
  return new_branch;
}

int GetThreadIdForHookableQuarantineBranch([[maybe_unused]] void* tcache) {
  return internal::base::PlatformThread::CurrentId();
}

int GetCurrentThreadIdForHookableQuarantineBranch() {
  return internal::base::PlatformThread::CurrentId();
}

void ZapForHookableQuarantineBranch(void* allocator,
                                    void* object,
                                    size_t size,
                                    size_t zap_max) {
  PA_UNSAFE_TODO(memset(reinterpret_cast<uint8_t*>(object),
                        internal::kFreedByte, std::min(size, zap_max)));
}

void FreeObjectForHookableQuarantineBranch(void* allocator, void* object) {
  PartitionRoot* root = reinterpret_cast<PartitionRoot*>(allocator);
  root->Free<FreeFlags::kNoHooks | FreeFlags::kNoMemoryToolOverride>(object);
}

void DestructHookableQuarantineBranch(void* object) {
  HookableSchedulerLoopQuarantineBranch<true>* branch =
      reinterpret_cast<HookableSchedulerLoopQuarantineBranch<true>*>(object);
  delete branch;
}

constinit SchedulerLoopQuarantineBranchHooks g_hook_for_testing = {
    GetOrCreateHookableQuarantineBranch,
    GetThreadIdForHookableQuarantineBranch,
    GetCurrentThreadIdForHookableQuarantineBranch,
    ZapForHookableQuarantineBranch,
    FreeObjectForHookableQuarantineBranch,
};

bool FreeOverrideHookForHookableQuarantineBranch(void* address,
                                                 FreeFlags flags) {
  // If `kSchedulerLoopQuarantine` is not specified, the original `Free()`
  // should work.
  if (!internal::ContainsFlags(flags, FreeFlags::kSchedulerLoopQuarantine)) {
    return false;
  }

  auto* branch = HookableSchedulerLoopQuarantineBranch<true>::Get();
  // Note: `branch->GetRoot()` checks `enable_quarantine_` with `PA_CHECK()`.
  if (!branch || !branch->IsQuarantineEnabledForTesting()) {
    return false;
  }

  // Obtain `PartitionRoot` instance for testing. Since `branch->GetRoot())` has
  // `PA_CHECK()`, we will check `root` here.
  PartitionRoot* root =
      reinterpret_cast<PartitionRoot*>(branch->GetRoot().GetAllocatorRoot());
  PA_CHECK(root);
  branch->Quarantine(
      ToQuarantineUnit<internal::HookableQuarantineTraits>(root, address));
  return true;
}

void DestroyHookableSchedulerLoopQuarantineBranch() {
  PA_CHECK(g_tls_key_for_testing != internal::kInvalidTlsKey);
  void* branch = internal::PartitionTlsGet(g_tls_key_for_testing);
  if (!branch) {
    return;
  }
  internal::PartitionTlsSet(g_tls_key_for_testing, nullptr);
  DestructHookableQuarantineBranch(branch);
}

}  // namespace

ScopedHookableSchedulerLoopQuarantine::ScopedHookableSchedulerLoopQuarantine(
    HookableSchedulerLoopQuarantineRoot& quarantine_root)
    : root_(quarantine_root) {
  if (g_tls_key_for_testing == internal::kInvalidTlsKey) {
    PA_CHECK(internal::PartitionTlsCreate(&g_tls_key_for_testing,
                                          DestructHookableQuarantineBranch));
  }
  PA_CHECK(!g_allocator_root_for_testing);
  g_allocator_root_for_testing = &root_;
  g_thread_bounded_config =
      reinterpret_cast<PartitionRoot*>(quarantine_root.GetAllocatorRoot())
          ->GetThreadBoundSchedulerLoopQuarantineConfigForTesting();  // IN-TEST

  PartitionAllocHooks::SetOverrideHooks(
      nullptr, FreeOverrideHookForHookableQuarantineBranch, nullptr);
  SchedulerLoopQuarantineBranchHooks::Install(g_hook_for_testing);
}

ScopedHookableSchedulerLoopQuarantine::
    ~ScopedHookableSchedulerLoopQuarantine() {
  PartitionAllocHooks::SetOverrideHooks(nullptr, nullptr, nullptr);
  // Note: need to destroy `HookableSchedulerLoopQuarantineBranch` instance for
  // current thread. If the current testing thread continues to run another
  // test, the `HookableSchedulerLoopQuarantineBranch` instance may be reused.
  // Since the instance may have instances created at the previous test, we may
  // see crashes and so on. This is important to avoid test flakiness.
  DestroyHookableSchedulerLoopQuarantineBranch();
  SchedulerLoopQuarantineBranchHooks::Reset();
  PA_CHECK(g_allocator_root_for_testing == &root_);
  g_allocator_root_for_testing = nullptr;
}

HookableSchedulerLoopQuarantineBranch<true>*
ScopedHookableSchedulerLoopQuarantine::GetQuarantineBranch() {
  return HookableSchedulerLoopQuarantineBranch<true>::Get();
}

void ScopedHookableSchedulerLoopQuarantine::
    ReconfigureSchedulerLoopQuarantineForCurrentThread(
        const internal::SchedulerLoopQuarantineConfig& config) {
  HookableSchedulerLoopQuarantineBranch<true>::Get()->Configure(root_, config);
}

}  // namespace partition_alloc
