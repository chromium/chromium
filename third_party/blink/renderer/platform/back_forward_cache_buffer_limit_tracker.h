// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_BACK_FORWARD_CACHE_BUFFER_LIMIT_TRACKER_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_BACK_FORWARD_CACHE_BUFFER_LIMIT_TRACKER_H_

#include <cstddef>

#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace blink {

// Singleton utility class for process-wide back-forward cache buffer limit
// tracking. All methods on BackForwardCacheBufferLimitTracker are
// concurrent-safe. Distinct ScopedBufferedBytes instances are safe across
// threads, while a single ScopedBufferedBytes instance is not thread-safe
// without external synchronization.
class PLATFORM_EXPORT BackForwardCacheBufferLimitTracker {
 public:
  // RAII helper that tracks bytes buffered while in back-forward cache in the
  // process-wide tracker and releases them on Reset() or destruction.
  class PLATFORM_EXPORT ScopedBufferedBytes {
   public:
    ScopedBufferedBytes() = default;
    ScopedBufferedBytes(ScopedBufferedBytes&&) = delete;
    ScopedBufferedBytes& operator=(ScopedBufferedBytes&&) = delete;
    ScopedBufferedBytes(const ScopedBufferedBytes&) = delete;
    ScopedBufferedBytes& operator=(const ScopedBufferedBytes&) = delete;
    ~ScopedBufferedBytes();

    void Add(size_t num_bytes);
    void Reset();

   private:
    size_t num_bytes_ = 0;
  };

  // Returns the singleton instance of this class.
  static BackForwardCacheBufferLimitTracker& Get();

  bool IsUnderPerProcessBufferLimit() LOCKS_EXCLUDED(lock_);

  size_t total_bytes_buffered_for_testing() LOCKS_EXCLUDED(lock_);

  // Overrides the per-process buffer limit for testing and returns the previous
  // limit.
  size_t SetMaxBufferedBytesPerProcessForTesting(size_t max_bytes)
      LOCKS_EXCLUDED(lock_);

  // Resets the process-wide buffered byte count to zero for testing.
  void ResetForTesting() LOCKS_EXCLUDED(lock_);

  BackForwardCacheBufferLimitTracker(BackForwardCacheBufferLimitTracker&) =
      delete;

 private:
  friend class base::NoDestructor<BackForwardCacheBufferLimitTracker>;

  BackForwardCacheBufferLimitTracker();

  void DidBufferBytes(size_t num_bytes) LOCKS_EXCLUDED(lock_);
  void DidRemoveBytes(size_t total_bytes) LOCKS_EXCLUDED(lock_);

  base::Lock lock_;

  size_t max_buffered_bytes_per_process_ GUARDED_BY(lock_);

  // The total bytes buffered by all network requests while frozen due to
  // back-forward cache. Protected by `lock_` since requests may run on main or
  // background threads.
  size_t total_bytes_buffered_ GUARDED_BY(lock_) = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_BACK_FORWARD_CACHE_BUFFER_LIMIT_TRACKER_H_
