// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SYNCHRONIZATION_TAGGED_METRIC_LOCK_H_
#define BASE_SYNCHRONIZATION_TAGGED_METRIC_LOCK_H_

#include "base/base_export.h"
#include "base/check.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/lock_metrics_recorder_tags.h"
#include "base/synchronization/lock_subtle.h"
#include "base/thread_annotations.h"

namespace base {

// A lock annotated with metric tags for tracking lock contention.
//
// Usage:
// `TaggedMetricLock` is used to measure and categorize lock acquisition
// times under UMA metrics.
//
// Must be acquired using `base::TaggedMetricAutoLock`. Attempting to pass a
// `TaggedMetricLock` to standard `base::AutoLock` will result in a compile-time
// type error.
//
// Tag Selection:
// Pass a `LockMetricTagPtr` (for example `&kMojoChannelLockTag`) whose parent
// chain includes `kBaseLockMetricTag`. When contended, `LockMetricsRecorder`
// walks the `parent()` chain and records to every ancestor histogram.
//
// Example Usage:
//   inline constexpr base::LockMetricTag kMojoTag("BaseLock.Mojo",
//                                                 &base::kBaseLockMetricTag);
//   inline constexpr base::LockMetricTag kMojoChannelLockTag(
//       "BaseLock.MojoChannel", &kMojoTag);
//
//   class MojoChannel {
//    public:
//     MojoChannel() : lock_(&kMojoChannelLockTag) {}
//
//     void WriteMessage() {
//       base::TaggedMetricAutoLock auto_lock(lock_);
//       // Critical section...
//     }
//
//    private:
//     base::TaggedMetricLock lock_;
//   };
class LOCKABLE BASE_EXPORT TaggedMetricLock {
 public:
  explicit TaggedMetricLock(LockMetricTagPtr tag) : tag_(tag) {
    CHECK(*tag == kBaseLockMetricTag || tag->HasAncestor(kBaseLockMetricTag));
  }

  TaggedMetricLock(const TaggedMetricLock&) = delete;
  TaggedMetricLock& operator=(const TaggedMetricLock&) = delete;

  bool Try(subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_TRYLOCK_FUNCTION(true) {
    return lock_.Try(tracking);
  }

  void Acquire(subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_LOCK_FUNCTION() {
    lock_.Acquire(tag_, tracking);
  }

  // Overrides the tag at acquisition time with a descendant of `tag_`.
  void Acquire(LockMetricTagPtr override_tag,
               subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_LOCK_FUNCTION() {
    CHECK(override_tag->HasAncestor(*tag_));
    lock_.Acquire(override_tag, tracking);
  }

  void Release() UNLOCK_FUNCTION() { lock_.Release(); }
  void AssertAcquired() const ASSERT_EXCLUSIVE_LOCK() {
    lock_.AssertAcquired();
  }
  void AssertNotHeld() const { lock_.AssertNotHeld(); }

  const LockMetricTag& tag() const { return *tag_; }

 private:
  Lock lock_;
  LockMetricTagPtr tag_;
};

// A helper that acquires the given `TaggedMetricLock` while in scope.
// `TaggedMetricAutoLock` can only be used to acquire a `TaggedMetricLock`.
// Lock tags can optionally be overridden at acquisition time.
//
// Example Usage:
//   inline constexpr base::LockMetricTag kWriteMessageTag(
//       "BaseLock.MojoWriteMessage", &kMojoChannelLockTag);
//
//   class MojoChannel {
//    public:
//     MojoChannel() : lock_(&kMojoChannelLockTag) {}
//
//     void WriteMessage() {
//       // Acquires lock_ and overrides the tag with a descendant for this site.
//       base::TaggedMetricAutoLock auto_lock(lock_, &kWriteMessageTag);
//       // Critical section...
//     }
//
//    private:
//     base::TaggedMetricLock lock_;
//   };
class [[nodiscard]] SCOPED_LOCKABLE BASE_EXPORT TaggedMetricAutoLock {
  STACK_ALLOCATED();

 public:
  explicit TaggedMetricAutoLock(
      TaggedMetricLock& lock,
      subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_LOCK_FUNCTION(lock)
      : lock_(lock) {
    lock_.Acquire(tracking);
  }

  // Overrides the lock's tag at acquisition time with a descendant tag
  // (`CHECK`-enforced via `override_tag->HasAncestor(lock.tag())`).
  TaggedMetricAutoLock(
      TaggedMetricLock& lock,
      LockMetricTagPtr override_tag,
      subtle::LockTracking tracking = subtle::LockTracking::kDisabled)
      EXCLUSIVE_LOCK_FUNCTION(lock)
      : lock_(lock) {
    lock_.Acquire(override_tag, tracking);
  }

  TaggedMetricAutoLock(const TaggedMetricAutoLock&) = delete;
  TaggedMetricAutoLock& operator=(const TaggedMetricAutoLock&) = delete;

  ~TaggedMetricAutoLock() UNLOCK_FUNCTION() {
    lock_.AssertAcquired();
    lock_.Release();
  }

 private:
  TaggedMetricLock& lock_;
};

}  // namespace base

#endif  // BASE_SYNCHRONIZATION_TAGGED_METRIC_LOCK_H_
