// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERFORMANCE_MANAGER_MEMORY_BALLAST_MEMORY_BALLAST_H_
#define COMPONENTS_PERFORMANCE_MANAGER_MEMORY_BALLAST_MEMORY_BALLAST_H_

#include <stddef.h>
#include <stdint.h>

#include "base/byte_size.h"
#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/memory/raw_span.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/timer/timer.h"

namespace performance_manager {

// When enabled, the browser process creates a MemoryBallast (see below), to
// measure the impact of higher memory usage on other metrics.
BASE_DECLARE_FEATURE(kMemoryBallast);

// Allocates and fills a fixed amount of memory ("ballast"). Then, depending on
// the mode, frees it, retains it, or retains it and periodically reads either
// the ballast or a small buffer. Must be used on a single sequence.
class MemoryBallast {
 public:
  // Each mode is the control group of the next one.
  enum class Mode {
    // The ballast is allocated and filled, then freed immediately. This is the
    // same setup work as in the other modes, without holding the memory.
    kControl,
    // The ballast is allocated and filled, then retained until this object is
    // destroyed, without being accessed again.
    kIdle,
    // Like `kWarm`, but the periodic reads are done on a small reused buffer
    // instead of on the ballast.
    kIdleWithTouchTimer,
    // Like `kIdle`, and every page of the ballast is periodically read.
    kWarm,
  };

  struct Params {
    Mode mode;
    // Size of the ballast. Must be a multiple of the page allocation
    // granularity.
    base::ByteSize size;
    // Interval between touches, in `kIdleWithTouchTimer` and `kWarm` modes.
    base::TimeDelta touch_interval;
  };

  // What the last touch read.
  struct TouchResult {
    // Number of pages read.
    size_t page_count = 0;
    // Sum of the bytes read (one per page).
    uint64_t sum = 0;
  };

  // Allocates and fills the ballast, according to `params`. If the ballast
  // can't be allocated, does nothing else. Records whether the allocation
  // succeeded in a histogram.
  explicit MemoryBallast(const Params& params);
  MemoryBallast(const MemoryBallast&) = delete;
  MemoryBallast& operator=(const MemoryBallast&) = delete;
  ~MemoryBallast();

  // Returns a ballast bound to a USER_BLOCKING sequence if `kMemoryBallast` is
  // enabled, or a null SequenceBound otherwise.
  static base::SequenceBound<MemoryBallast> CreateIfEnabled();

  // Returns `kMemoryBallast`'s params, clamped to valid values.
  static Params GetParamsFromFeature();

  // Returns the ballast held, which is empty in `kControl` mode or if it
  // couldn't be allocated.
  base::span<const uint8_t> ballast_for_testing() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return ballast_;
  }

  // Returns what the last touch read, or a zero-initialized TouchResult if no
  // touch occurred yet.
  const TouchResult& last_touch_for_testing() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return last_touch_;
  }

 private:
  // Frees the ballast, if held.
  void Free() VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Does the periodic reads of `kIdleWithTouchTimer` and `kWarm` modes.
  void Touch();

  // Fills the first half of each page of the ballast with random bytes and the
  // second half with zeros, so that pages are compressible.
  void Fill() VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Reads one byte per page for `size` bytes, wrapping around `memory` if it
  // is smaller, and returns what it read. Not inlined so that the same code
  // runs whether `memory` is the ballast or the work buffer.
  NOINLINE TouchResult TouchPages(base::span<const uint8_t> memory, size_t size)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);

  const Params params_;

  // The ballast, allocated with partition_alloc::AllocPages(). Empty if it
  // couldn't be allocated, or once it is freed in `kControl` mode.
  base::raw_span<uint8_t> ballast_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Receives the reads that aren't done on the ballast, in
  // `kIdleWithTouchTimer` mode. Allocated in all modes, so that they do the
  // same setup work.
  base::HeapArray<uint8_t> work_buffer_ GUARDED_BY_CONTEXT(sequence_checker_);

  // What the last touch read. Storing it prevents the optimizer from eliding
  // the reads in practice.
  TouchResult last_touch_ GUARDED_BY_CONTEXT(sequence_checker_);

  base::RepeatingTimer touch_timer_ GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace performance_manager

#endif  // COMPONENTS_PERFORMANCE_MANAGER_MEMORY_BALLAST_MEMORY_BALLAST_H_
