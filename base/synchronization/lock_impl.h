// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SYNCHRONIZATION_LOCK_IMPL_H_
#define BASE_SYNCHRONIZATION_LOCK_IMPL_H_

#include <cstdint>
#include <utility>

#include "base/base_export.h"
#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/dcheck_is_on.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/stack_allocated.h"
#include "base/synchronization/lock_metrics_recorder_tags.h"
#include "base/synchronization/lock_subtle.h"
#include "base/synchronization/synchronization_buildflags.h"
#include "base/thread_annotations.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_types.h"
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
#include <errno.h>
#include <pthread.h>
#include <string.h>
#endif

namespace base {
class Lock;
class ConditionVariable;
class LockMetricTag;

inline constexpr LockMetricTag kBaseLockMetricTag("BaseLock");

namespace win {
namespace internal {
class AutoNativeLock;
class ScopedHandleVerifier;
}  // namespace internal
}  // namespace win

namespace internal {

// This class implements the underlying platform-specific spin-lock mechanism
// used for the Lock class. Do not use, use Lock instead.
class BASE_EXPORT LockImpl {
 public:
  LockImpl(const LockImpl&) = delete;
  LockImpl& operator=(const LockImpl&) = delete;

#if BUILDFLAG(IS_POSIX)
  // Sets the maximum number of yields before blocking in the kernel.
  static void SetTrySpinCount(int64_t spin_count);
  static int64_t GetTrySpinCountForTesting();
#endif

 private:
  friend class base::Lock;
  friend class base::ConditionVariable;
  friend class base::win::internal::AutoNativeLock;
  friend class base::win::internal::ScopedHandleVerifier;

#if BUILDFLAG(IS_WIN)
  using NativeHandle = CHROME_SRWLOCK;
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  using NativeHandle = pthread_mutex_t;
#endif

  LockImpl();
  ~LockImpl();

  // If the lock is not held, take it and return true.  If the lock is already
  // held by something else, immediately return false.
  inline bool Try();

  // Default lock acquisition with `BaseLock` tag.
  inline void Lock();

  // Takes `LockMetricTagPtr` for recording lock acquisition times.
  inline void Lock(LockMetricTagPtr tag);

  // Release the lock.  This must only be called by the lock's holder: after
  // a successful call to Try, or a call to Lock.
  inline void Unlock();

  // Return the native underlying lock.
  // TODO(awalker): refactor lock and condition variables so that this is
  // unnecessary.
  NativeHandle* native_handle() { return &native_handle_; }

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  // Whether this lock will attempt to use priority inheritance.
  static bool PriorityInheritanceAvailable();
#endif

#if BUILDFLAG(IS_POSIX)
  // Repeatedly attempts to acquire the lock, yielding the processor between
  // attempts. Returns true if the lock was acquired, false if the maximum
  // number of yields was reached.
  bool TrySpin();
#endif

  // Must only be called after an initial `Try()` has failed under contention.
  NOINLINE void LockInternal(LockMetricTagPtr tag);
  NativeHandle native_handle_;
};

// Takes `LockMetricTagPtr` for recording lock acquisition times.
inline void LockImpl::Lock(LockMetricTagPtr tag) {
  // Try the lock first to acquire it cheaply if it's not contended. Try() is
  // cheap on platforms with futex-type locks, as it doesn't call into the
  // kernel. Not marked `[[likely]]`, as:
  // 1. We don't know how much contention the lock would experience
  // 2. This may lead to weird-looking code layout when inlined into a caller
  // with `[[(un)likely]]` attributes.
  if (Try()) {
    return;
  }

  LockInternal(tag);
}

inline void LockImpl::Lock() {
  Lock(&kBaseLockMetricTag);
}

#if BUILDFLAG(IS_WIN)
bool LockImpl::Try() {
  return !!::TryAcquireSRWLockExclusive(
      reinterpret_cast<PSRWLOCK>(&native_handle_));
}

void LockImpl::Unlock() {
  ::ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&native_handle_));
}

#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)

#if DCHECK_IS_ON()
BASE_EXPORT void LogTryLockFailure(int rv);
BASE_EXPORT void LogUnlockFailure(int rv);

ALWAYS_INLINE void dcheck_trylock_result(int rv) {
  if (rv != 0 && rv != EBUSY) [[unlikely]] {
    LogTryLockFailure(rv);
  }
}

ALWAYS_INLINE void dcheck_unlock_result(int rv) {
  if (rv != 0) [[unlikely]] {
    LogUnlockFailure(rv);
  }
}
#endif

bool LockImpl::Try() {
  int rv = pthread_mutex_trylock(&native_handle_);
#if DCHECK_IS_ON()
  dcheck_trylock_result(rv);
#endif
  return rv == 0;
}

void LockImpl::Unlock() {
  [[maybe_unused]] int rv = pthread_mutex_unlock(&native_handle_);
#if DCHECK_IS_ON()
  dcheck_unlock_result(rv);
#endif
}
#endif

// This is an implementation used for AutoLock templated on the lock type.
template <class LockType>
class [[nodiscard]] SCOPED_LOCKABLE BasicAutoLock {
  STACK_ALLOCATED();

 public:
  template <typename... Args>
    requires requires(LockType& l, Args&&... args) {
      l.Acquire(std::forward<Args>(args)...);
    }
  explicit BasicAutoLock(LockType& lock, Args&&... args)
      EXCLUSIVE_LOCK_FUNCTION(lock)
      : lock_(lock) {
    lock_.Acquire(std::forward<Args>(args)...);
  }

  BasicAutoLock(const BasicAutoLock&) = delete;
  BasicAutoLock& operator=(const BasicAutoLock&) = delete;

  ~BasicAutoLock() UNLOCK_FUNCTION() {
    lock_.AssertAcquired();
    lock_.Release();
  }

 private:
  LockType& lock_;
};

template <class LockType, typename... Args>
BasicAutoLock(LockType&, Args&&...) -> BasicAutoLock<LockType>;

// This is an implementation used for MovableAutoLock templated on the lock
// type.
template <class LockType>
class [[nodiscard]] SCOPED_LOCKABLE BasicMovableAutoLock {
 public:
  template <typename... Args>
    requires requires(LockType& l, Args&&... args) {
      l.Acquire(std::forward<Args>(args)...);
    }
  explicit BasicMovableAutoLock(LockType& lock, Args&&... args)
      EXCLUSIVE_LOCK_FUNCTION(lock)
      : lock_(&lock) {
    lock_->Acquire(std::forward<Args>(args)...);
  }

  BasicMovableAutoLock(const BasicMovableAutoLock&) = delete;
  BasicMovableAutoLock& operator=(const BasicMovableAutoLock&) = delete;
  BasicMovableAutoLock(BasicMovableAutoLock&& other)
      : lock_(std::exchange(other.lock_, nullptr)) {}
  BasicMovableAutoLock& operator=(BasicMovableAutoLock&& other) = delete;

  ~BasicMovableAutoLock() UNLOCK_FUNCTION() {
    // The lock may have been moved out.
    if (lock_) {
      lock_->AssertAcquired();
      lock_->Release();
    }
  }

 private:
  // RAW_PTR_EXCLUSION: Stack-scoped.
  RAW_PTR_EXCLUSION LockType* lock_;
};

template <class LockType, typename... Args>
BasicMovableAutoLock(LockType&, Args&&...) -> BasicMovableAutoLock<LockType>;

// This is an implementation used for AutoTryLock templated on the lock type.
template <class LockType>
class [[nodiscard]] SCOPED_LOCKABLE BasicAutoTryLock {
  STACK_ALLOCATED();

 public:
  // The `LOCKS_EXCLUDED(lock)` annotation requires that the caller has not
  // acquired `lock`. Without the annotation, Clang's Thread Safety Analysis
  // would generate a false positive despite correct usage. For instance, a
  // caller that checks `is_acquired()` before writing to guarded data would be
  // flagged with "writing variable 'foo' requires holding 'lock' exclusively."
  // See <https://crbug.com/340196356>.
  explicit BasicAutoTryLock(
      LockType& lock,
      subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      LOCKS_EXCLUDED(lock)
      : lock_(lock), is_acquired_(lock_.Try(tracking)) {}

  BasicAutoTryLock(const BasicAutoTryLock&) = delete;
  BasicAutoTryLock& operator=(const BasicAutoTryLock&) = delete;

  ~BasicAutoTryLock() UNLOCK_FUNCTION() {
    if (is_acquired_) {
      lock_.AssertAcquired();
      lock_.Release();
    }
  }

  bool is_acquired() const EXCLUSIVE_TRYLOCK_FUNCTION(true) {
    return is_acquired_;
  }

 private:
  LockType& lock_;
  const bool is_acquired_;
};

template <class LockType>
BasicAutoTryLock(LockType&,
                 subtle::LockTracking = subtle::LockTracking::kDisabled)
    -> BasicAutoTryLock<LockType>;

// This is an implementation used for AutoUnlock templated on the lock type.
//
// Clang's `SCOPED_LOCKABLE` only supports scoped acquisition, not scoped
// release (it does not re-add the lock to the held set in `~BasicAutoUnlock`).
// Annotating the constructor with `EXCLUSIVE_LOCKS_REQUIRED(lock)` still
// verifies at compile time that the caller holds `lock`.
template <class LockType>
class [[nodiscard]] BasicAutoUnlock {
  STACK_ALLOCATED();

 public:
  explicit BasicAutoUnlock(LockType& lock)
      EXCLUSIVE_LOCKS_REQUIRED(lock) NO_THREAD_SAFETY_ANALYSIS : lock_(lock) {
    // We require our caller to have the lock.
    lock_.AssertAcquired();
    lock_.Release();
  }

  BasicAutoUnlock(const BasicAutoUnlock&) = delete;
  BasicAutoUnlock& operator=(const BasicAutoUnlock&) = delete;

  ~BasicAutoUnlock() NO_THREAD_SAFETY_ANALYSIS { lock_.Acquire(); }

 private:
  LockType& lock_;
};

template <class LockType>
BasicAutoUnlock(LockType&) -> BasicAutoUnlock<LockType>;

// This is an implementation used for AutoLockMaybe templated on the lock type.
template <class LockType>
class [[nodiscard]] SCOPED_LOCKABLE BasicAutoLockMaybe {
  STACK_ALLOCATED();

 public:
  template <typename... Args>
    requires requires(LockType& l, Args&&... args) {
      l.Acquire(std::forward<Args>(args)...);
    }
  explicit BasicAutoLockMaybe(LockType* lock, Args&&... args)
      EXCLUSIVE_LOCK_FUNCTION(lock)
      : lock_(lock) {
    if (lock_) {
      lock_->Acquire(std::forward<Args>(args)...);
    }
  }

  BasicAutoLockMaybe(const BasicAutoLockMaybe&) = delete;
  BasicAutoLockMaybe& operator=(const BasicAutoLockMaybe&) = delete;

  ~BasicAutoLockMaybe() UNLOCK_FUNCTION() {
    if (lock_) {
      lock_->AssertAcquired();
      lock_->Release();
    }
  }

 private:
  LockType* const lock_;
};

template <class LockType, typename... Args>
BasicAutoLockMaybe(LockType*, Args&&...) -> BasicAutoLockMaybe<LockType>;

// This is an implementation used for ReleasableAutoLock templated on the lock
// type.
template <class LockType>
class [[nodiscard]] SCOPED_LOCKABLE BasicReleasableAutoLock {
  STACK_ALLOCATED();

 public:
  template <typename... Args>
    requires requires(LockType& l, Args&&... args) {
      l.Acquire(std::forward<Args>(args)...);
    }
  explicit BasicReleasableAutoLock(LockType* lock, Args&&... args)
      EXCLUSIVE_LOCK_FUNCTION(lock)
      : lock_(lock) {
    DCHECK(lock_);
    lock_->Acquire(std::forward<Args>(args)...);
  }

  BasicReleasableAutoLock(const BasicReleasableAutoLock&) = delete;
  BasicReleasableAutoLock& operator=(const BasicReleasableAutoLock&) = delete;

  ~BasicReleasableAutoLock() UNLOCK_FUNCTION() {
    if (lock_) {
      lock_->AssertAcquired();
      lock_->Release();
    }
  }

  void Release() UNLOCK_FUNCTION() {
    DCHECK(lock_);
    lock_->AssertAcquired();
    lock_->Release();
    lock_ = nullptr;
  }

 private:
  LockType* lock_;
};

template <class LockType, typename... Args>
BasicReleasableAutoLock(LockType*, Args&&...)
    -> BasicReleasableAutoLock<LockType>;

}  // namespace internal

// Check to see whether the current kernel supports priority inheritance
// properly by adjusting process priorities to boost the futex owner.
BASE_EXPORT bool KernelSupportsPriorityInheritanceFutex();

}  // namespace base

#endif  // BASE_SYNCHRONIZATION_LOCK_IMPL_H_
