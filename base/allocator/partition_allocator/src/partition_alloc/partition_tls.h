// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_PARTITION_TLS_H_
#define PARTITION_ALLOC_PARTITION_TLS_H_

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/immediate_crash.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_lock.h"
#include "partition_alloc/partition_stats.h"

#if PA_BUILDFLAG(IS_POSIX) || PA_BUILDFLAG(IS_FUCHSIA)
#include <pthread.h>
#endif

#if PA_BUILDFLAG(IS_WIN)
#include "partition_alloc/partition_alloc_base/win/windows_types.h"
#endif

// Barebones TLS implementation for use in PartitionAlloc. This doesn't use the
// general chromium TLS handling to avoid dependencies, but more importantly
// because it allocates memory.
namespace partition_alloc::internal {

class ThreadCache;
struct PartitionTls;

class PA_COMPONENT_EXPORT(PARTITION_ALLOC) PartitionTlsRegistry {
 public:
  static constexpr PartitionTlsRegistry& Instance();

  inline constexpr PartitionTlsRegistry();

  void Register(PartitionTls* tls);
  void Unregister(PartitionTls* tls);

  static internal::Lock& GetLock() { return Instance().lock_; }

  PartitionTls* list_head() const PA_EXCLUSIVE_LOCKS_REQUIRED(GetLock()) {
    return list_head_;
  }

  bool IsRegisteredForTesting(PartitionTls* tls);
  void ResetForTesting();

 private:
  static PartitionTlsRegistry g_instance_;
  internal::Lock lock_;
  PartitionTls* list_head_ PA_GUARDED_BY(GetLock()) = nullptr;
};

constexpr PartitionTlsRegistry::PartitionTlsRegistry() = default;

constexpr PartitionTlsRegistry& PartitionTlsRegistry::Instance() {
  return g_instance_;
}

#if PA_BUILDFLAG(ENABLE_AUTO_PARTITIONING)
constexpr inline size_t kMaxThreadCacheIndex = 4;
#else
constexpr inline size_t kMaxThreadCacheIndex = 1;
#endif

constexpr inline uintptr_t kTombstone = 1;
constexpr inline uintptr_t kTombstoneMask = ~kTombstone;

// Byte size reserved per `ThreadCache` slot inside `PartitionTls`.
//
// `PartitionTls` embeds raw storage for `ThreadCache` by value to avoid an
// extra pointer indirection on allocation fast paths, while keeping this header
// standalone (`ThreadCache` is incomplete here because
// `thread_cache_internal.h` includes `partition_tls.h`).
// `kThreadCacheStorageSize` must therefore match `sizeof(ThreadCache)` for the
// active build configuration:
// - Base size (1368 B on 64-bit, 768 B on 32-bit): `ThreadCache` fields,
//   `buckets_` (72 * 16 B on 64-bit, 80 * 8 B on 32-bit), and embedded
//   `SchedulerLoopQuarantineBranch` (144 B on 64-bit, 80 B on 32-bit; on
//   32-bit x86 POSIX, 4-byte `uint64_t` struct alignment omits 4 B of
//   `ThreadCache` tail padding from `ThreadAllocStats` when `DCHECKS_ARE_ON`
//   or lock reentrancy checks add 4 B).
// - `ENABLE_PARTITION_LOCK_PRIORITY_INHERITANCE` (+8 B on 64-bit): PI futex
//   fields in `SpinningMutex` inside `SchedulerLoopQuarantineBranch::lock_`.
// - `DCHECKS_ARE_ON` (+8 B on 32-bit): `ThreadCache::is_in_thread_cache_`
//   (fits in existing padding after `thread_id_` on 64-bit).
// - `EXPENSIVE_DCHECKS_ARE_ON` / `ENABLE_PARTITION_LOCK_REENTRANCY_CHECK`
//   (+8 B on 64-bit; on 32-bit, +8 B when `DCHECKS_ARE_ON` is off, otherwise
//   fits in the existing padding from `is_in_thread_cache_`):
//   `Lock::owning_thread_ref_` inside `SchedulerLoopQuarantineBranch::lock_`.
//
// Two-way `static_assert`s in `ThreadCache::Create()` (`thread_cache.cc`)
// enforce both `sizeof(ThreadCache) <= kThreadCacheStorageSize` and
// `kThreadCacheStorageSize - sizeof(ThreadCache) <= 8`, so any change to
// `sizeof(ThreadCache)` triggers a compile-time failure pointing here.
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
constexpr inline size_t kThreadCacheStorageSize =
    1368 + (PA_BUILDFLAG(ENABLE_PARTITION_LOCK_PRIORITY_INHERITANCE) ? 8 : 0) +
    ((PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON) ||
      PA_BUILDFLAG(ENABLE_PARTITION_LOCK_REENTRANCY_CHECK))
         ? 8
         : 0);
#else
constexpr inline size_t kThreadCacheStorageSize =
    768 +
    ((PA_BUILDFLAG(DCHECKS_ARE_ON) || PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON) ||
      PA_BUILDFLAG(ENABLE_PARTITION_LOCK_REENTRANCY_CHECK))
         ? 8
         : 0);
#endif

// Per-thread state stored either statically in `.tls` (Windows non-component
// builds) or heap-allocated as a single 64-byte-aligned block in the internal
// partition:
//
//   +---------------------------------------------------------------+  0 B
//   | thread_cache_storage[0 .. kMaxThreadCacheIndex - 1]           |
//   |   Placed at offset 0 on a 64-byte cache-line boundary so the  |
//   |   hot `ThreadCache` header fits cleanly in Cache Line 0 and   |
//   |   `ThreadCache::GetEnclosingTls()` needs no offset arithmetic |
//   |   when `kMaxThreadCacheIndex == 1`. Each slot is              |
//   |   `kThreadCacheStorageSize` zero-initialized bytes where      |
//   |   `ThreadCache::Create()` constructs a `ThreadCache` in-place |
//   |   via placement new (and `IsValid()` checks hot               |
//   |   `active_bucket_count_ != 0`).                               |
//   +---------------------------------------------------------------+
//   | thread_cache_stats                                            |
//   +---------------------------------------------------------------+  align 64
//   | next_, prev_, is_registered, [is_tombstone],                  |
//   | [disallow_allocations]                                        |
//   |   Cold cross-thread registry pointers and lifecycle flags,    |
//   |   separated onto a dedicated 64-byte cache line to prevent    |
//   |   false sharing with the owning thread's hot fast paths.      |
//   +---------------------------------------------------------------+
struct alignas(64) PartitionTls {
  alignas(uint64_t) std::array<std::array<uint8_t, kThreadCacheStorageSize>,
                               kMaxThreadCacheIndex> thread_cache_storage = {};
  ThreadCacheStats thread_cache_stats = {};

  // Pointers for PartitionTlsRegistry's intrusive doubly-linked list, isolated
  // on a separate cache line from hot same-thread fields above.
  alignas(64) PartitionTls* next_
      PA_GUARDED_BY(PartitionTlsRegistry::GetLock()) = nullptr;
  PartitionTls* prev_ PA_GUARDED_BY(PartitionTlsRegistry::GetLock()) = nullptr;
  // Written only under `PartitionTlsRegistry::GetLock()` by the owning thread;
  // atomic so `TlsDestructor()` can skip acquiring `GetLock()` under the
  // Windows OS Loader Lock for threads that never created a `ThreadCache`.
  std::atomic<bool> is_registered{false};
#if PA_CONFIG(PARTITION_TLS_USE_STATIC_THREAD_LOCAL)
  bool is_tombstone = false;
#endif
#if PA_CONFIG(HAS_ALLOCATION_GUARD)
  bool disallow_allocations = false;
#endif

  PA_RETURNS_NONNULL PA_ALWAYS_INLINE ThreadCache* GetThreadCache(
      size_t index) {
    PA_DCHECK(index < kMaxThreadCacheIndex);
    return reinterpret_cast<ThreadCache*>(&thread_cache_storage[index]);
  }

  PA_RETURNS_NONNULL PA_ALWAYS_INLINE const ThreadCache* GetThreadCache(
      size_t index) const {
    PA_DCHECK(index < kMaxThreadCacheIndex);
    return reinterpret_cast<const ThreadCache*>(&thread_cache_storage[index]);
  }

  PA_ALWAYS_INLINE ThreadCacheStats* GetThreadCacheStats() {
    return &thread_cache_stats;
  }

  PA_ALWAYS_INLINE void ClearThreadCache(size_t index) {
    thread_cache_storage[index].fill(0);
    thread_cache_stats = {};
  }
};

static_assert(alignof(PartitionTls) == 64);
static_assert(offsetof(PartitionTls, thread_cache_storage) == 0);
static_assert(offsetof(PartitionTls, next_) % 64 == 0);
static_assert(std::is_trivially_destructible_v<PartitionTls>);

#if PA_BUILDFLAG(IS_POSIX) || PA_BUILDFLAG(IS_FUCHSIA)
using PartitionTlsKey = pthread_key_t;

#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
// Address of Bionic's TLS_SLOT_APP for the current thread.
PA_ALWAYS_INLINE void** GetAndroidTLS() {
  constexpr size_t kAndroidFastTlsSlot = 2;  // TLS_SLOT_APP

  // Mirrors Bionic's internal `__get_tls()` (see
  // https://cs.android.com/android/platform/superproject/+/android-latest-release:bionic/libc/platform/bionic/tls.h
  // and `bionic/libc/private/__get_tls.h`), reading the architecture-specific
  // thread pointer into `result`:
  // - ARM64: `TPIDR_EL0` (EL0 read/write software thread ID register).
  // - ARM32: CP15 `TPIDRURO` (`c13, c0, 3`, user read-only thread ID register).
  // - x86_64 / x86: `%fs:0` / `%gs:0` (`TLS_SLOT_SELF`, which Bionic
  //   initializes to point to the thread's own TCB base).
  void** result;
#if PA_BUILDFLAG(PA_ARCH_CPU_ARM64)
  asm("mrs %0, tpidr_el0" : "=r"(result));
#elif PA_BUILDFLAG(PA_ARCH_CPU_ARMEL)
  asm("mrc p15, 0, %0, c13, c0, 3" : "=r"(result));
#elif PA_BUILDFLAG(PA_ARCH_CPU_X86_64)
  asm("movq %%fs:0, %0" : "=r"(result));
#elif PA_BUILDFLAG(PA_ARCH_CPU_X86)
  asm("movl %%gs:0, %0" : "=r"(result));
#else
#error "Unsupported architecture for Android fast TLS."
#endif
  // SAFETY: `result` is the thread pointer, which on every Bionic thread points
  // at the TCB: at least slots 0..MAX_TLS_SLOT (7) are always mapped, and
  // TLS_SLOT_APP is slot 2 on arm/arm64/x86/x64 (riscv64 uses -6). See
  // https://cs.android.com/android/platform/superproject/+/android-latest-release:bionic/libc/platform/bionic/tls_defines.h;l=94;drc=55060f004b0edc30cadfaacc44c923847223cfed.
  return PA_UNSAFE_BUFFERS(&result[kAndroidFastTlsSlot]);
}

// Whether `GetTls()` may use TLS_SLOT_APP in this process.
//
// The slot is a single process-wide resource with no arbitration: Bionic
// reserves it "for apps" (API 29+), and other native components claim it too
// (e.g. the Go runtime keeps its goroutine pointer there). Chrome and WebView
// ship the same native library, so this cannot be a build-time decision.
// `PartitionAllocSupport::ReconfigureAfterFeatureListInit()` enables the slot
// (guarded by `kPartitionAllocAndroidFastTls`) in every process type Chrome
// owns, excluding WebView host processes where the embedding app's other native
// code may own it; test suites enable it too. Until then, and forever in
// processes that never enable it, `GetTls()` uses the pthread key.
//
// The pthread key is the source of truth in every case; the slot is only a
// per-thread cache of it, populated by `SetPartitionTls()` (only for
// `g_tls_key`, never by generic `PartitionTlsSet()` callers) and, for threads
// which already had a `PartitionTls` when the slot was enabled, lazily by
// `GetTlsSlowPath()`. Relaxed ordering is therefore enough: both paths are
// correct whichever value a thread observes, and the flag is never cleared.
//
// Cost: this flag is read through the GOT like the other PartitionAlloc
// globals on the fast path; lld (official builds) relaxes that to a PC-relative
// access, so the check is one load and a well-predicted branch.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
extern std::atomic<bool> g_android_fast_tls_enabled;

PA_ALWAYS_INLINE bool IsAndroidFastTlsEnabled() {
  return g_android_fast_tls_enabled.load(std::memory_order_relaxed);
}

// Mirrors `value` into Bionic's TLS_SLOT_APP for `g_tls_key`, if enabled in
// this process.
PA_ALWAYS_INLINE void StoreAndroidTLS(void* value) {
  if (IsAndroidFastTlsEnabled()) {
    *GetAndroidTLS() = value;
  }
}
#endif  // PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)

PA_ALWAYS_INLINE bool PartitionTlsCreate(PartitionTlsKey* key,
                                         void (*destructor)(void*)) {
  return !pthread_key_create(key, destructor);
}

// Only on x86_64, the implementation is not stable on ARM64. For instance, in
// macOS 11, the TPIDRRO_EL0 registers holds the CPU index in the low bits,
// which is not the case in macOS 12. See libsyscall/os/tsd.h in XNU
// (_os_tsd_get_direct() is used by pthread_getspecific() internally).
#if PA_BUILDFLAG(IS_MAC) && PA_BUILDFLAG(PA_ARCH_CPU_X86_64)

PA_ALWAYS_INLINE void* FastTlsGet(PartitionTlsKey index) {
  // On macOS, pthread_getspecific() is in libSystem, so a call to it has to go
  // through PLT. However, and contrary to some other platforms, *all* TLS keys
  // are in a static array in the thread structure. So they are *always* at a
  // fixed offset from the segment register holding the thread structure
  // address.
  //
  // We could use _pthread_getspecific_direct(), but it is not
  // exported. However, on all macOS versions we support, the TLS array is at
  // %gs. This is used in V8 to back up InternalGetExistingThreadLocal(), and
  // can also be seen by looking at pthread_getspecific() disassembly:
  //
  // libsystem_pthread.dylib`pthread_getspecific:
  // libsystem_pthread.dylib[0x7ff800316099] <+0>: movq   %gs:(,%rdi,8), %rax
  // libsystem_pthread.dylib[0x7ff8003160a2] <+9>: retq
  //
  // This function is essentially inlining the content of pthread_getspecific()
  // here.
  intptr_t result;
  static_assert(sizeof index <= sizeof(intptr_t));
  asm("movq %%gs:(,%1,8), %0;"
      : "=r"(result)
      : "r"(static_cast<intptr_t>(index)));

  return reinterpret_cast<void*>(result);
}

#endif  // PA_BUILDFLAG(IS_MAC) && PA_BUILDFLAG(PA_ARCH_CPU_X86_64)

// Reads the pthread key, which is authoritative; `GetTls()` is the fast path.
PA_ALWAYS_INLINE void* PartitionTlsGet(PartitionTlsKey key) {
#if PA_BUILDFLAG(IS_MAC) && PA_BUILDFLAG(PA_ARCH_CPU_X86_64)
  PA_DCHECK(pthread_getspecific(key) == FastTlsGet(key));
  return FastTlsGet(key);
#else
  return pthread_getspecific(key);
#endif
}

PA_ALWAYS_INLINE void PartitionTlsSet(PartitionTlsKey key, void* value) {
  int ret = pthread_setspecific(key, value);
  PA_DCHECK(!ret);
}

#elif PA_BUILDFLAG(IS_WIN)
using PartitionTlsKey = unsigned long;

PA_COMPONENT_EXPORT(PARTITION_ALLOC)
bool PartitionTlsCreate(PartitionTlsKey* key, void (*destructor)(void*));

PA_ALWAYS_INLINE void* PartitionTlsGet(PartitionTlsKey key) {
  // Accessing TLS resets the last error, which then makes |GetLastError()|
  // return something misleading. While this means that properly using
  // |GetLastError()| is difficult, there is currently code in Chromium which
  // expects malloc() to *not* reset it. Meaning that we either have to fix this
  // code, or pay the cost of saving/restoring it.
  //
  // Source:
  // https://docs.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-tlsgetvalue
  // "Functions that return indications of failure call SetLastError() when they
  // fail. They generally do not call SetLastError() when they succeed. The
  // TlsGetValue() function is an exception to this general rule. The
  // TlsGetValue() function calls SetLastError() to clear a thread's last error
  // when it succeeds."
  DWORD saved_error = GetLastError();
  void* ret = TlsGetValue(key);
  // Only non-zero errors need to be restored.
  if (saved_error) [[unlikely]] {
    SetLastError(saved_error);
  }
  return ret;
}

PA_ALWAYS_INLINE void PartitionTlsSet(PartitionTlsKey key, void* value) {
  BOOL ret = TlsSetValue(key, value);
  PA_DCHECK(ret);
}

// Registers a callback for DLL_PROCESS_DETACH events.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void PartitionTlsSetOnDllProcessDetach(void (*callback)());

#else
using PartitionTlsKey = int;

PA_ALWAYS_INLINE void* PartitionTlsGet(PartitionTlsKey key) = delete;

PA_ALWAYS_INLINE void PartitionTlsSet(PartitionTlsKey key,
                                      void* value) = delete;

#endif  // PA_BUILDFLAG(IS_WIN)

constexpr inline PartitionTlsKey kInvalidTlsKey =
    static_cast<PartitionTlsKey>(-1);

#if PA_CONFIG(PARTITION_TLS_USE_STATIC_THREAD_LOCAL)
// Strictly non-component build; `thread_local` cannot be `dllexport` on Win.
extern constinit thread_local PartitionTls g_tls;

PA_ALWAYS_INLINE bool IsTombstoneSlow() {
  return g_tls.is_tombstone;
}

PA_RETURNS_NONNULL PA_ALWAYS_INLINE PartitionTls* GetTls() {
  return &g_tls;
}
#else
extern PA_COMPONENT_EXPORT(
    PARTITION_ALLOC) std::atomic<PartitionTlsKey> g_tls_key;

// Returns the global TLS key. It is safe to use relaxed memory ordering
// because:
// 1. `g_tls_key` is monotonically initialized once under a lock from
//    `kInvalidTlsKey` to a valid key and never modified or unset afterward.
// 2. If a thread sees a stale `kInvalidTlsKey`, it falls back to the slow path
//    (`EnsureThreadSpecificDataInitialized()`), which acquires `g_tls_key_lock`
//    and establishes synchronization with the initializing thread.
// 3. The key is an opaque scalar handle passed by value to OS TLS APIs. Each
//    thread independently allocates and accesses its own `PartitionTls` in its
//    own TLS slot, so there are no cross-thread data dependencies published via
//    this key.
PA_ALWAYS_INLINE PartitionTlsKey GetTlsKey() {
  return g_tls_key.load(std::memory_order_relaxed);
}

PA_ALWAYS_INLINE bool IsTlsPtrTombstone(void* ptr) {
  return reinterpret_cast<uintptr_t>(ptr) == kTombstone;
}

PA_ALWAYS_INLINE bool IsTlsPtrValid(void* ptr) {
  return reinterpret_cast<uintptr_t>(ptr) & kTombstoneMask;
}

PA_COMPONENT_EXPORT(PARTITION_ALLOC) PartitionTls* GetTlsSlowPath();

PA_ALWAYS_INLINE bool IsTombstoneSlow() {
  PartitionTlsKey key = GetTlsKey();
  if (key == kInvalidTlsKey) [[unlikely]] {
    return false;
  }
  void* ptr = PartitionTlsGet(key);
  return IsTlsPtrTombstone(ptr);
}

PA_ALWAYS_INLINE PartitionTls* GetTls() {
  PartitionTls* tls = nullptr;
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  // The slot is readable on every thread from the start, so `g_tls_key` is not
  // needed on the fast path. If the slot is not yet populated, check
  // `GetTlsKey() == kInvalidTlsKey` before entering `GetTlsSlowPath()` so
  // nothing writes to TLS_SLOT_APP before
  // `EnsureThreadSpecificDataInitialized()` has registered `TlsDestructor`.
  if (IsAndroidFastTlsEnabled()) [[likely]] {
    tls = reinterpret_cast<PartitionTls*>(*GetAndroidTLS());
  } else
#endif  // PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  {
    PartitionTlsKey key = GetTlsKey();
    if (key == kInvalidTlsKey) [[unlikely]] {
      return nullptr;
    }
    tls = reinterpret_cast<PartitionTls*>(PartitionTlsGet(key));
  }

  if (!IsTlsPtrValid(tls)) [[unlikely]] {
    if (IsTlsPtrTombstone(tls)) {
      return nullptr;
    }
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
    if (GetTlsKey() == kInvalidTlsKey) [[unlikely]] {
      return nullptr;
    }
#endif  // PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
    // On Android fast TLS, either this thread has no `PartitionTls` yet, or it
    // got one before the slot was enabled; `GetTlsSlowPath()` consults the key
    // and fills the slot in both cases.
    tls = GetTlsSlowPath();
  }
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  PA_DCHECK(!tls || !IsAndroidFastTlsEnabled() ||
            PartitionTlsGet(GetTlsKey()) == tls);
#endif  // PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  return tls;
}

// Sets PartitionAlloc's own `g_tls_key` value and, when Android fast TLS is
// enabled, mirrors it into Bionic's TLS_SLOT_APP. Generic `PartitionTlsSet()`
// callers (such as GWP-ASan's `ThreadLocalState`) use separate keys and must
// not touch TLS_SLOT_APP.
PA_ALWAYS_INLINE void SetPartitionTls(PartitionTlsKey key, void* value) {
  PA_DCHECK(key == GetTlsKey());
  PartitionTlsSet(key, value);
#if PA_CONFIG(CAN_USE_ANDROID_FAST_TLS)
  StoreAndroidTLS(value);
#endif
}
#endif  // PA_CONFIG(PARTITION_TLS_USE_STATIC_THREAD_LOCAL)

PA_COMPONENT_EXPORT(PARTITION_ALLOC) void EnsureThreadSpecificDataInitialized();

PA_COMPONENT_EXPORT(PARTITION_ALLOC) void RemoveTombstoneForTesting();

void TlsDestructor(void* data);

}  // namespace partition_alloc::internal

#endif  // PARTITION_ALLOC_PARTITION_TLS_H_
