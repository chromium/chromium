// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/partition_tls.h"

#include <pthread.h>

#include "partition_alloc/build_config.h"
#include "partition_alloc/internal/thread_cache_internal.h"
#include "partition_alloc/internal_allocator.h"
#include "partition_alloc/partition_alloc.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_lock.h"

#if !PA_BUILDFLAG(IS_POSIX) && !PA_BUILDFLAG(IS_FUCHSIA)
#error "This file is only for POSIX or Fuchsia platforms."
#endif

namespace partition_alloc::internal {

PA_COMPONENT_EXPORT(PARTITION_ALLOC)
std::atomic<PartitionTlsKey> g_tls_key{kInvalidTlsKey};

namespace {
Lock g_tls_key_lock;
}  // namespace

#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
constinit std::atomic<bool> g_android_fast_tls_enabled{false};
#endif

void EnsureThreadSpecificDataInitialized() {
  if (GetTlsKey() != kInvalidTlsKey) {
    return;
  }
  ScopedGuard scoped_locker(g_tls_key_lock);
  if (GetTlsKey() != kInvalidTlsKey) {
    return;
  }

  PartitionTlsKey key;
  bool ok = PartitionTlsCreate(&key, TlsDestructor);
  PA_CHECK(ok);
  g_tls_key.store(key, std::memory_order_release);
}

PartitionTls* GetTlsSlowPath() {
  EnsureThreadSpecificDataInitialized();
  PartitionTlsKey key = GetTlsKey();
  if (key == kInvalidTlsKey) {
    return nullptr;
  }
  void* existing = PartitionTlsGet(key);
  if (IsTlsPtrTombstone(existing)) {
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
    // The key holds a tombstone from teardown before the slot was enabled;
    // mirror it into the slot so further `GetTls()` calls during teardown
    // avoid the slow path. The slot must not be owned by anybody else in a
    // process which enabled it.
    PA_CHECK(!IsAndroidFastTlsEnabled() || !*GetAndroidTLS() ||
             *GetAndroidTLS() == existing);
    StoreAndroidTLS(existing);
#endif
    return nullptr;
  }
  if (existing) {
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
    // The key is populated but the slot is not: this thread got its
    // `PartitionTls` before the slot was enabled in this process. Cache it now.
    // The slot must not be owned by anybody else in a process which enabled
    // it.
    PA_CHECK(!IsAndroidFastTlsEnabled() || !*GetAndroidTLS() ||
             *GetAndroidTLS() == existing);
    StoreAndroidTLS(existing);
#endif
    return static_cast<PartitionTls*>(existing);
  }
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  // First `PartitionTls` on this thread: the slot is either untouched, or a
  // tombstone cleared for testing. Anything else belongs to someone else.
  PA_CHECK(!IsAndroidFastTlsEnabled() || !IsTlsPtrValid(*GetAndroidTLS()));
#endif
  PartitionTls* tls = ConstructAtInternalPartition<PartitionTls>();
  PartitionTlsRegistry::Instance().Register(tls);
  SetPartitionTls(key, tls);
  return tls;
}

void TlsDestructor(void* value) {
  if (!IsTlsPtrValid(value)) {
    return;
  }
  auto* tls = static_cast<PartitionTls*>(value);

  PartitionTlsKey key = GetTlsKey();
  if (key != kInvalidTlsKey) {
    SetPartitionTls(key, reinterpret_cast<void*>(kTombstone));
  }

  PartitionTlsRegistry::Instance().Unregister(tls);

  for (size_t i = 0; i < kMaxThreadCacheIndex; i++) {
    auto* tcache = tls->GetThreadCache(i);
    if (ThreadCache::IsValid(tcache)) {
      tcache->~ThreadCache();
      tls->ClearThreadCache(i);
    }
  }

  DestroyAtInternalPartition(tls);
}

void RemoveTombstoneForTesting() {
  PartitionTlsKey key = GetTlsKey();
  if (key != kInvalidTlsKey) {
    if (IsTombstoneSlow()) {
      SetPartitionTls(key, nullptr);
    }
  }
}

}  // namespace partition_alloc::internal

#if PA_BUILDFLAG(IS_ANDROID)
namespace partition_alloc {

void EnableAndroidFastTls() {
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  internal::g_android_fast_tls_enabled.store(true, std::memory_order_relaxed);
#endif
}

}  // namespace partition_alloc
#endif  // PA_BUILDFLAG(IS_ANDROID)
