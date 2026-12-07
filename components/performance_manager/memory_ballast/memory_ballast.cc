// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/memory_ballast/memory_ballast.h"

#include <stdint.h>

#include <algorithm>

#include "base/bits.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/location.h"
#include "base/memory/page_size.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/rand_util.h"
#include "base/system/sys_info.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "partition_alloc/page_allocator.h"
#include "partition_alloc/page_allocator_constants.h"

namespace performance_manager {

BASE_FEATURE(kMemoryBallast, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

constexpr base::FeatureParam<MemoryBallast::Mode>::Option kModeOptions[] = {
    {MemoryBallast::Mode::kControl, "control"},
    {MemoryBallast::Mode::kIdle, "idle"},
    {MemoryBallast::Mode::kIdleWithTouchTimer, "idle_with_touch_timer"},
    {MemoryBallast::Mode::kWarm, "warm"},
};

// The params are read once, so they don't use the BASE_FEATURE_PARAM() macros,
// which add code to cache the values.
constexpr base::FeatureParam<MemoryBallast::Mode> kMode{
    &kMemoryBallast, "Mode", MemoryBallast::Mode::kIdle, &kModeOptions};
// The experiment is expected to configure a smaller size on 32-bit, where a
// large allocation is likely to exhaust address space.
constexpr base::FeatureParam<int> kSizeMb{&kMemoryBallast, "SizeMb", 100};
// If non-negative, sets the ballast size as a percentage of total physical
// memory, overriding `SizeMb`.
constexpr base::FeatureParam<int> kSizePercent{&kMemoryBallast, "SizePercent",
                                               -1};
constexpr base::FeatureParam<base::TimeDelta> kTouchInterval{
    &kMemoryBallast, "TouchInterval", base::Seconds(10)};

// Maximum ballast size.
constexpr base::ByteSize kMaxSize = base::GiB(4);

// Size of the buffer that is read instead of the ballast in
// `kIdleWithTouchTimer` mode. A multiple of the page size on all platforms.
// Only one byte per page is read, so a touch keeps reading the same few cache
// lines (at most 16), which stay in the CPU cache.
constexpr base::ByteSize kWorkBufferSize = base::KiB(64);

constexpr base::TimeDelta kMinTouchInterval = base::Seconds(1);

// Returns `size` of writable memory, or an empty span if it can't be
// allocated. Pages are allocated from the OS rather than from the heap, to
// measure the impact of memory held at the OS level, without the overhead of
// the heap allocator.
base::span<uint8_t> AllocateBallast(base::ByteSize size) {
  if (!base::IsValueInRangeForNumericType<size_t>(size.InBytes())) {
    return {};
  }
  const size_t size_bytes = base::checked_cast<size_t>(size.InBytes());
  void* const pages = partition_alloc::AllocPages(
      nullptr, size_bytes,
      partition_alloc::internal::PageAllocationGranularity(),
      partition_alloc::PageAccessibilityConfiguration(
          partition_alloc::PageAccessibilityConfiguration::kReadWrite));
  if (!pages) {
    return {};
  }
  // SAFETY: AllocPages() returned `size_bytes` of writable memory.
  return UNSAFE_BUFFERS(
      base::span<uint8_t>(static_cast<uint8_t*>(pages), size_bytes));
}

base::ByteSize GetSizeFromFeature() {
  const int size_percent = kSizePercent.Get();
  if (size_percent >= 0) {
    const uint64_t total_ram_bytes =
        base::SysInfo::AmountOfTotalPhysicalMemory().InBytes();
    const uint64_t size_bytes =
        (base::ClampedNumeric<uint64_t>(total_ram_bytes) *
         static_cast<uint64_t>(size_percent)) /
        100u;
    return base::ByteSize(base::bits::AlignDown<uint64_t>(
        std::min(size_bytes, kMaxSize.InBytes()),
        partition_alloc::internal::PageAllocationGranularity()));
  }
  return std::min(base::MiB(static_cast<uint64_t>(std::max(kSizeMb.Get(), 0))),
                  kMaxSize);
}

}  // namespace

MemoryBallast::MemoryBallast(const Params& params)
    : params_(params),
      work_buffer_(
          base::HeapArray<uint8_t>::WithSize(kWorkBufferSize.InBytes())) {
  if (params_.size.is_zero()) {
    return;
  }

  // Run without a ballast rather than crash if it can't be allocated, so that
  // clients which can't allocate it stay in the experiment.
  ballast_ = AllocateBallast(params_.size);
  base::UmaHistogramBoolean(
      "PerformanceManager.MemoryBallast.AllocationSuccess", !ballast_.empty());
  if (ballast_.empty()) {
    return;
  }
  Fill();

  if (params_.mode == Mode::kControl) {
    // The setup work above is the same as in the other modes, so that they
    // only differ from this mode by holding the ballast.
    Free();
    return;
  }

  if (params_.mode == Mode::kIdleWithTouchTimer ||
      params_.mode == Mode::kWarm) {
    touch_timer_.Start(FROM_HERE, params_.touch_interval, this,
                       &MemoryBallast::Touch);
  }
}

MemoryBallast::~MemoryBallast() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Free();
}

// static
base::SequenceBound<MemoryBallast> MemoryBallast::CreateIfEnabled() {
  if (!base::FeatureList::IsEnabled(kMemoryBallast)) {
    return {};
  }
  // The sequence may block, because filling and touching the ballast can cause
  // a lot of page faults.
  return base::SequenceBound<MemoryBallast>(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::TaskPriority::USER_BLOCKING, base::MayBlock(),
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN}),
      GetParamsFromFeature());
}

// static
MemoryBallast::Params MemoryBallast::GetParamsFromFeature() {
  return {
      .mode = kMode.Get(),
      .size = GetSizeFromFeature(),
      .touch_interval = std::max(kTouchInterval.Get(), kMinTouchInterval),
  };
}

void MemoryBallast::Free() {
  if (ballast_.empty()) {
    return;
  }
  const base::span<uint8_t> ballast = ballast_;
  ballast_ = {};
  partition_alloc::FreePages(ballast.data(), ballast.size());
}

void MemoryBallast::Touch() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The touch timer is only started in these modes.
  CHECK(params_.mode == Mode::kIdleWithTouchTimer ||
        params_.mode == Mode::kWarm);
  last_touch_ = TouchPages(params_.mode == Mode::kWarm
                               ? base::span<const uint8_t>(ballast_)
                               : base::span<const uint8_t>(work_buffer_),
                           ballast_.size());
}

void MemoryBallast::Fill() {
  const size_t page_size = base::GetPageSize();
  // SplitMix64. Much faster than base::RandUint64(), which is needed to fill
  // large amounts of memory.
  uint64_t random_state = base::RandUint64();
  const auto next_random = [&random_state] {
    uint64_t z = (random_state += 0x9e3779b97f4a7c15);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
  };
  uint64_t value = 0;
  const auto value_bytes = base::byte_span_from_ref(value);
  base::span<uint8_t> remaining = ballast_;
  // The ballast is made of whole pages, and half a page is a multiple of the
  // size of `value`. The span operations below CHECK otherwise.
  //
  // In practice, the optimizer doesn't elide the writes below even though the
  // ballast is never read, or only partially: it doesn't know what the
  // functions that allocate and free its memory do, so it can't prove that
  // nothing reads it.
  while (!remaining.empty()) {
    auto [random_part, zero_part] =
        remaining.take_first(page_size).split_at(page_size / 2);
    while (!random_part.empty()) {
      value = next_random();
      random_part.take_first(value_bytes.size()).copy_from(value_bytes);
    }
    std::ranges::fill(zero_part, 0);
  }
}

MemoryBallast::TouchResult MemoryBallast::TouchPages(
    base::span<const uint8_t> memory,
    size_t size) {
  const size_t page_size = base::GetPageSize();
  TouchResult result;
  size_t offset = 0;
  for (size_t touched = 0; touched < size; touched += page_size) {
    // In practice, the optimizer doesn't elide this read, because its value
    // contributes to `last_touch_`.
    result.sum += memory[offset];
    ++result.page_count;
    offset += page_size;
    if (offset >= memory.size()) {
      offset = 0;
    }
  }
  return result;
}

}  // namespace performance_manager
