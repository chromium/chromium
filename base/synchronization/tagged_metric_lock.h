// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SYNCHRONIZATION_TAGGED_METRIC_LOCK_H_
#define BASE_SYNCHRONIZATION_TAGGED_METRIC_LOCK_H_

#include <concepts>
#include <utility>

#include "base/synchronization/lock_impl.h"
#include "base/synchronization/lock_metrics_recorder_tags.h"
#include "base/synchronization/lock_subtle.h"
#include "base/thread_annotations.h"

namespace base {

class ConditionVariable;

// Tag type for overriding a `TaggedMetricLock`'s metric tag with a descendant
// tag at a specific acquisition site.
template <const LockMetricTag& kOverrideTag>
struct LockMetricTagOverride {};

namespace internal {

// Concept satisfied by lock types that can be wrapped by `TaggedMetricLock`
// (such as `base::Lock` and `base::internal::CheckedLock`). `TaggedMetricLock`
// itself intentionally does not satisfy `TaggableLock`, preventing nested
// tagged locks at declaration time.
template <typename T>
concept TaggableLock = requires(T& lock,
                                const T& const_lock,
                                LockMetricTagPtr tag,
                                subtle::LockTracking tracking) {
  lock.Acquire(tag, tracking);
  lock.Release();
  const_lock.AssertAcquired();
  const_lock.AssertNotHeld();
};

}  // namespace internal

// A zero-overhead lock decorator that binds a compile-time `LockMetricTag` to
// any `internal::TaggableLock` (such as `base::Lock` or
// `base::internal::CheckedLock`).
//
// `sizeof(TaggedMetricLock<LockType, kTag>) == sizeof(LockType)`. Acquire with
// `base::TaggedMetricAutoLock` (and `TaggedMetricAutoLockMaybe`,
// `TaggedMetricMovableAutoLock`, `TaggedMetricAutoTryLock`,
// `TaggedMetricAutoUnlock`, `TaggedMetricReleasableAutoLock`).
//
// Individual acquisition sites can override `kTag` with a descendant tag via
// `LockMetricTagOverride<kOverrideTag>{}` (statically verified with
// `kOverrideTag.HasAncestor(kTag)`).
//
// Example Usage:
//   inline constexpr base::LockMetricTag kMojoCoreTag(
//       "BaseLock.Mojo", &base::kBaseLockMetricTag);
//   inline constexpr base::LockMetricTag kMojoChannelTag(
//       "BaseLock.MojoChannel", &kMojoCoreTag);
//
//   class MojoChannel {
//    public:
//     void WriteMessage() {
//       base::TaggedMetricAutoLock auto_lock(lock_);
//       // Critical section...
//     }
//
//    private:
//     base::TaggedMetricLock<base::Lock, kMojoChannelTag> lock_;
//   };
template <internal::TaggableLock LockType, const LockMetricTag& kTag>
class LOCKABLE TaggedMetricLock {
  static_assert(kTag == kBaseLockMetricTag ||
                    kTag.HasAncestor(kBaseLockMetricTag),
                "TaggedMetricLock tags must include kBaseLockMetricTag in "
                "their parent chain.");

 public:
  TaggedMetricLock() = default;

  template <typename... Args>
    requires(sizeof...(Args) > 0 && std::constructible_from<LockType, Args...>)
  explicit TaggedMetricLock(Args&&... args)
      : lock_(std::forward<Args>(args)...) {}

  TaggedMetricLock(const TaggedMetricLock&) = delete;
  TaggedMetricLock& operator=(const TaggedMetricLock&) = delete;

  ~TaggedMetricLock() = default;

  // Used only for Clang's thread-annotation negative capabilities; left
  // undefined intentionally.
  TaggedMetricLock& operator!();

  bool Try(subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
    requires requires(LockType& l, subtle::LockTracking t) {
      { l.Try(t) } -> std::convertible_to<bool>;
    }
  EXCLUSIVE_TRYLOCK_FUNCTION(true) {
    return lock_.Try(tracking);
  }

  void Acquire(subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_LOCK_FUNCTION() {
    lock_.Acquire(&kTag, tracking);
  }

  template <const LockMetricTag& kOverrideTag>
    requires(kOverrideTag.HasAncestor(kTag))
  void Acquire(LockMetricTagOverride<kOverrideTag>,
               subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_LOCK_FUNCTION() {
    lock_.Acquire(&kOverrideTag, tracking);
  }

  void Release() UNLOCK_FUNCTION() { lock_.Release(); }
  void AssertAcquired() const ASSERT_EXCLUSIVE_LOCK() {
    lock_.AssertAcquired();
  }
  void AssertNotHeld() const { lock_.AssertNotHeld(); }

  // Returns a const reference to the underlying lock for read-only interop such
  // as `CheckedLock` predecessor tracking. Mutable access is private to
  // `ConditionVariable` so callers cannot bypass metric tagging or
  // `-Wthread-safety`.
  const LockType& underlying_lock() const { return lock_; }

 private:
  friend class ConditionVariable;

  LockType& mutable_underlying_lock() { return lock_; }

  LockType lock_;
};

namespace internal {

template <typename T>
inline constexpr bool kIsTaggedMetricLock = false;

template <TaggableLock LockType, const LockMetricTag& kTag>
inline constexpr bool kIsTaggedMetricLock<TaggedMetricLock<LockType, kTag>> =
    true;

template <typename T>
concept TaggedMetricLockType = kIsTaggedMetricLock<T>;

}  // namespace internal

// Scoped RAII lock guards constrained to `TaggedMetricLock` instantiations.
// These mirror `AutoLock`, `AutoLockMaybe`, `MovableAutoLock`, `AutoTryLock`,
// `AutoUnlock`, and `ReleasableAutoLock` (and forward per-site
// `LockMetricTagOverride` tags where applicable). Clients must not rely on
// these remaining aliases of `internal::Basic*`.

// Acquires a `TaggedMetricLock` for the lifetime of the guard.
template <internal::TaggedMetricLockType LockType>
using TaggedMetricAutoLock = internal::BasicAutoLock<LockType>;

// Acquires a nullable `TaggedMetricLock*` for the lifetime of the guard.
template <internal::TaggedMetricLockType LockType>
using TaggedMetricAutoLockMaybe = internal::BasicAutoLockMaybe<LockType>;

// Acquires a `TaggedMetricLock` with move-transferable ownership.
template <internal::TaggedMetricLockType LockType>
using TaggedMetricMovableAutoLock = internal::BasicMovableAutoLock<LockType>;

// Attempts to acquire a `TaggedMetricLock` without blocking for the guard's
// scope.
template <internal::TaggedMetricLockType LockType>
using TaggedMetricAutoTryLock = internal::BasicAutoTryLock<LockType>;

// Temporarily releases an already-held `TaggedMetricLock` for the guard's
// scope and reacquires it on destruction.
template <internal::TaggedMetricLockType LockType>
using TaggedMetricAutoUnlock = internal::BasicAutoUnlock<LockType>;

// Acquires a `TaggedMetricLock*` for the guard's scope with support for early
// `Release()`.
template <internal::TaggedMetricLockType LockType>
using TaggedMetricReleasableAutoLock =
    internal::BasicReleasableAutoLock<LockType>;

}  // namespace base

#endif  // BASE_SYNCHRONIZATION_TAGGED_METRIC_LOCK_H_
