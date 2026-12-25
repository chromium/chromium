// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/buildflags.h"

#if !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <tuple>
#include <vector>

#include "partition_alloc/address_space_randomization.h"
#include "partition_alloc/bounds_checks.h"
#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/dangling_raw_ptr_checks.h"
#include "partition_alloc/in_slot_metadata.h"
#include "partition_alloc/internal/partition_root_internal.h"
#include "partition_alloc/internal/quarantine_coordinator_internal.h"
#include "partition_alloc/memory_reclaimer.h"
#include "partition_alloc/page_allocator_constants.h"
#include "partition_alloc/partition_address_space.h"
#include "partition_alloc/partition_alloc_allocation_data.h"
#include "partition_alloc/partition_alloc_base/bits.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/containers/span.h"
#include "partition_alloc/partition_alloc_base/cpu.h"
#include "partition_alloc/partition_alloc_base/logging.h"
#include "partition_alloc/partition_alloc_base/numerics/checked_math.h"
#include "partition_alloc/partition_alloc_base/rand_util.h"
#include "partition_alloc/partition_alloc_base/system/sys_info.h"
#include "partition_alloc/partition_alloc_base/test/gtest_util.h"
#include "partition_alloc/partition_alloc_base/thread_annotations.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread_for_testing.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_for_testing.h"
#include "partition_alloc/partition_alloc_forward.h"
#include "partition_alloc/partition_alloc_hooks.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_bucket.h"
#include "partition_alloc/partition_cookie.h"
#include "partition_alloc/partition_freelist_entry.h"
#include "partition_alloc/partition_page.h"
#include "partition_alloc/partition_stats.h"
#include "partition_alloc/reservation_offset_table.h"
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "partition_alloc/slot_address_and_size.h"
#include "partition_alloc/slot_start.h"
#include "partition_alloc/tagging.h"
#include "partition_alloc/thread_isolation/thread_isolation.h"
#include "partition_alloc/use_death_tests.h"
#include "testing/gtest/include/gtest/gtest.h"

#if defined(__ARM_FEATURE_MEMORY_TAGGING)
#include <arm_acle.h>
#endif

#if PA_BUILDFLAG(IS_POSIX)
#if PA_BUILDFLAG(IS_LINUX)
// We need PKEY_DISABLE_WRITE in this file; glibc defines it in sys/mman.h but
// it's actually Linux-specific and other Linux libcs define it in linux/mman.h.
// We have to include both to be sure we get the definition.
#include <linux/mman.h>
#endif  // PA_BUILDFLAG(IS_LINUX)
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/time.h>
#endif  // PA_BUILDFLAG(IS_POSIX)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && PA_BUILDFLAG(IS_MAC)
#include <OpenCL/opencl.h>
#endif

#if PA_BUILDFLAG(IS_MAC)
#include "partition_alloc/partition_alloc_base/mac/mac_util.h"
#endif

#if PA_BUILDFLAG(ENABLE_PKEYS)
#include <sys/syscall.h>
#endif

// Headers for the AmountOfPhysicalMemory() function.
#if PA_BUILDFLAG(IS_FUCHSIA)
#include <lib/zx/vmar.h>
#include <lib/zx/vmo.h>
#include <zircon/syscalls.h>
#elif PA_BUILDFLAG(IS_WIN)
#include <windows.h>
#elif PA_BUILDFLAG(IS_APPLE)
#include <sys/sysctl.h>
#elif PA_BUILDFLAG(IS_POSIX)
#include <unistd.h>
#endif

#if PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_ANDROID) || \
    PA_BUILDFLAG(IS_CHROMEOS)
#include "partition_alloc/partition_alloc_base/debug/proc_maps_linux.h"  // nogncheck
#endif  // PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_ANDROID) ||
        // PA_BUILDFLAG(IS_CHROMEOS)

// In the MTE world, the upper bits of a pointer can be decorated with a tag,
// thus allowing many versions of the same pointer to exist. These macros take
// that into account when comparing.
#define PA_EXPECT_PTR_EQ(ptr1, ptr2)           \
  {                                            \
    EXPECT_EQ(UntagPtr(ptr1), UntagPtr(ptr2)); \
  }
#define PA_EXPECT_PTR_NE(ptr1, ptr2)           \
  {                                            \
    EXPECT_NE(UntagPtr(ptr1), UntagPtr(ptr2)); \
  }

namespace {

// Best effort to get the amount of physical memory available to the system.
// Returns 0 on failure.
uint64_t AmountOfPhysicalMemory() {
#if PA_BUILDFLAG(IS_FUCHSIA)
  return zx_system_get_physmem();
#elif PA_BUILDFLAG(IS_WIN)
  MEMORYSTATUSEX mem_status = {.dwLength = sizeof(mem_status)};
  if (GlobalMemoryStatusEx(&mem_status)) {
    return mem_status.ullTotalPhys;
  }
  return 0;
#elif PA_BUILDFLAG(IS_APPLE)
  uint64_t physical_memory;
  size_t size = sizeof(physical_memory);
  int rv = sysctlbyname("hw.memsize", &physical_memory, &size, nullptr, 0);
  PA_CHECK(rv == 0) << "sysctlbyname(\"hw.memsize\")";
  return physical_memory;
#elif PA_BUILDFLAG(IS_POSIX)
  long pages = sysconf(_SC_PHYS_PAGES);
  long page_size = sysconf(_SC_PAGESIZE);
  if (pages >= 0 && page_size >= 0) {
    return static_cast<uint64_t>(pages) * static_cast<uint64_t>(page_size);
  }
  return 0;
#else
  return 0;
#endif
}

bool IsLargeMemoryDevice() {
  // Treat any device with 4GiB or more of physical memory as a "large memory
  // device". We check for slightly less than GiB so that devices with a small
  // amount of memory not accessible to the OS still count as "large".
  //
  // Set to 4GiB, since we have 2GiB Android devices where tests flakily fail
  // (e.g. Nexus 5X, crbug.com/1191195).
  return AmountOfPhysicalMemory() >= 4000ULL * 1024 * 1024;
}

bool SetAddressSpaceLimit() {
#if !PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) || !PA_BUILDFLAG(IS_POSIX)
  // 32 bits => address space is limited already.
  return true;
#elif PA_BUILDFLAG(IS_POSIX) && !PA_BUILDFLAG(IS_APPLE)
  // macOS will accept, but not enforce, |RLIMIT_AS| changes. See
  // https://crbug.com/435269 and rdar://17576114.
  //
  // Note: This number must be not less than 6 GB, because with
  // sanitizer_coverage_flags=edge, it reserves > 5 GB of address space. See
  // https://crbug.com/674665.
  const size_t kAddressSpaceLimit = static_cast<size_t>(6144) * 1024 * 1024;
  struct rlimit limit;
  if (getrlimit(RLIMIT_DATA, &limit) != 0) {
    return false;
  }
  if (limit.rlim_cur == RLIM_INFINITY || limit.rlim_cur > kAddressSpaceLimit) {
    limit.rlim_cur = kAddressSpaceLimit;
    if (setrlimit(RLIMIT_DATA, &limit) != 0) {
      return false;
    }
  }
  return true;
#else
  return false;
#endif
}

bool ClearAddressSpaceLimit() {
#if !PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) || !PA_BUILDFLAG(IS_POSIX)
  return true;
#elif PA_BUILDFLAG(IS_POSIX)
  struct rlimit limit;
  if (getrlimit(RLIMIT_DATA, &limit) != 0) {
    return false;
  }
  limit.rlim_cur = limit.rlim_max;
  if (setrlimit(RLIMIT_DATA, &limit) != 0) {
    return false;
  }
  return true;
#else
  return false;
#endif
}

const auto kTestSizes = std::to_array<size_t>({
    1,
    17,
    100,
    partition_alloc::internal::SystemPageSize(),
    partition_alloc::internal::SystemPageSize() + 1,
    partition_alloc::PartitionRoot::GetDirectMapSlotSize(100),
    1 << 20,
    1 << 21,
});
constexpr size_t kTestSizesCount = std::size(kTestSizes);
// A lambda function for unit tests to try Free, FreeWithSize, and
// FreeWithSizeAndAlignment. It always takes a size_t argument, but ignores it
// for the regular Free.
using FreeFunction = void (*)(partition_alloc::PartitionRoot*,
                              void*,
                              size_t,
                              size_t);
constexpr size_t kNoAlignment = 0;

template <
    partition_alloc::AllocFlags alloc_flags,
    partition_alloc::FreeFlags free_flags = partition_alloc::FreeFlags::kNone>
void AllocateRandomly(partition_alloc::PartitionRoot* root,
                      size_t count,
                      FreeFunction free_func) {
  std::vector<void*> allocations(count, nullptr);
  std::vector<size_t> sizes(count, 0);
  for (size_t i = 0; i < count; ++i) {
    const size_t size = PA_UNSAFE_TODO(
        kTestSizes[partition_alloc::internal::base::RandGenerator(
            kTestSizesCount)]);
    allocations[i] = root->Alloc<alloc_flags>(size);
    sizes[i] = size;
    EXPECT_NE(nullptr, allocations[i]) << " size: " << size << " i: " << i;
  }

  for (size_t i = 0; i < count; ++i) {
    if (allocations[i]) {
      free_func(root, allocations[i], sizes[i], kNoAlignment);
    }
  }
}

void HandleOOM(size_t unused_size) {
  PA_LOG(FATAL) << "Out of memory";
}

int g_dangling_raw_ptr_detected_count = 0;
int g_dangling_raw_ptr_released_count = 0;

class CountDanglingRawPtr {
 public:
  CountDanglingRawPtr() {
    g_dangling_raw_ptr_detected_count = 0;
    g_dangling_raw_ptr_released_count = 0;
    old_detected_fn_ = partition_alloc::GetDanglingRawPtrDetectedFn();
    old_released_fn_ = partition_alloc::GetDanglingRawPtrReleasedFn();

    partition_alloc::SetDanglingRawPtrDetectedFn(
        CountDanglingRawPtr::DanglingRawPtrDetected);
    partition_alloc::SetDanglingRawPtrReleasedFn(
        CountDanglingRawPtr::DanglingRawPtrReleased);
  }
  ~CountDanglingRawPtr() {
    partition_alloc::SetDanglingRawPtrDetectedFn(old_detected_fn_);
    partition_alloc::SetDanglingRawPtrReleasedFn(old_released_fn_);
  }

 private:
  static void DanglingRawPtrDetected(uintptr_t) {
    g_dangling_raw_ptr_detected_count++;
  }
  static void DanglingRawPtrReleased(uintptr_t) {
    g_dangling_raw_ptr_released_count++;
  }

  partition_alloc::DanglingRawPtrDetectedFn* old_detected_fn_;
  partition_alloc::DanglingRawPtrReleasedFn* old_released_fn_;
};

}  // namespace

// Note: This test exercises interfaces inside the `partition_alloc`
// namespace, but inspects objects inside `partition_alloc::internal`.
// For ease of reading, the tests are placed into the latter namespace.
namespace partition_alloc::internal {

using BucketDistribution = PartitionRoot::BucketDistribution;
using SlotSpan = SlotSpanMetadata;

const size_t kTestAllocSize = 16;

constexpr size_t kPointerOffset = 0;
#if !PA_BUILDFLAG(USE_PARTITION_COOKIE)
constexpr size_t kExtraAllocSizeWithoutMetadata = 0ull;
#else
constexpr size_t kExtraAllocSizeWithoutMetadata = kCookieSize;
#endif  // !PA_BUILDFLAG(USE_PARTITION_COOKIE)

const char* type_name = nullptr;

void SetDistributionForPartitionRoot(PartitionRoot* root,
                                     BucketDistribution distribution) {
  switch (distribution) {
    case BucketDistribution::kNeutral:
      root->ResetBucketDistributionForTesting();
      break;
    case BucketDistribution::kDenser:
      root->SwitchToDenserBucketDistribution();
      break;
  }
}

struct PartitionAllocTestParam {
  BucketDistribution bucket_distribution;
  bool use_pkey_pool;
  FreeFunction free_func;
};

const std::vector<PartitionAllocTestParam> GetPartitionAllocTestParams() {
  std::vector<PartitionAllocTestParam> params;
  auto free_func = [](PartitionRoot* root, void* ptr, size_t, size_t) {
    root->FreeInline(ptr);
  };
  params.emplace_back(
      PartitionAllocTestParam{BucketDistribution::kNeutral, false, free_func});
  params.emplace_back(
      PartitionAllocTestParam{BucketDistribution::kDenser, false, free_func});
#if PA_BUILDFLAG(ENABLE_PKEYS)
  if (CPUHasPkeySupport()) {
    params.emplace_back(
        PartitionAllocTestParam{BucketDistribution::kNeutral, true, free_func});
    params.emplace_back(
        PartitionAllocTestParam{BucketDistribution::kDenser, true, free_func});
  }
#endif
  return params;
}

const std::vector<PartitionAllocTestParam>
GetPartitionAllocWithSizedFreeTestParams() {
  auto params = GetPartitionAllocTestParams();
  auto free_with_size_func = [](PartitionRoot* root, void* ptr, size_t size,
                                size_t) {
    root->Free(ptr, FreeSizeHint{size});
  };
  params.emplace_back(PartitionAllocTestParam{BucketDistribution::kNeutral,
                                              false, free_with_size_func});
  params.emplace_back(PartitionAllocTestParam{BucketDistribution::kDenser,
                                              false, free_with_size_func});
  return params;
}

const std::vector<PartitionAllocTestParam>
GetPartitionAllocWithFreeWithSizeAndAlignmentTestParams() {
  auto params = GetPartitionAllocTestParams();
  auto free_with_size_and_alignment_func = [](PartitionRoot* root, void* ptr,
                                              size_t size, size_t alignment) {
    root->Free(ptr, FreeSizeHint{size}, FreeAlignmentHint{alignment});
  };
  params.emplace_back(PartitionAllocTestParam{
      BucketDistribution::kNeutral, false, free_with_size_and_alignment_func});
  params.emplace_back(PartitionAllocTestParam{
      BucketDistribution::kDenser, false, free_with_size_and_alignment_func});
  return params;
}

class PartitionAllocTest
    : public testing::TestWithParam<PartitionAllocTestParam> {
 protected:
  class ScopedPageAllocation {
   public:
    ScopedPageAllocation(PartitionAllocator& allocator,
                         base::CheckedNumeric<size_t> npages)
        : allocator_(allocator),
          npages_(npages),
          ptr_(static_cast<char*>(allocator_.root()->Alloc(
              (npages * SystemPageSize() - ExtraAllocSize(allocator_))
                  .ValueOrDie(),
              type_name))) {}

    ~ScopedPageAllocation() { allocator_.root()->Free(ptr_); }

    void TouchAllPages() {
      PA_UNSAFE_TODO(
          memset(ptr_, 'A',
                 ((npages_ * SystemPageSize()) - ExtraAllocSize(allocator_))
                     .ValueOrDie()));
    }

    void* PageAtIndex(size_t index) {
      return PA_UNSAFE_TODO(ptr_ - kPointerOffset + (SystemPageSize() * index));
    }

   private:
    PartitionAllocator& allocator_;
    const base::CheckedNumeric<size_t> npages_;
    char* ptr_;
  };

  PartitionAllocTest() = default;

  ~PartitionAllocTest() override = default;

  struct PartitionTestOptions {
    bool use_memory_reclaimer = false;
    bool uncap_empty_slot_span_memory = false;
    bool set_bucket_distribution = false;
  };

  void InitializeTestRoot(PartitionRoot* root,
                          PartitionOptions opts,
                          PartitionTestOptions test_opts) {
    root->Init(opts);
    if (test_opts.use_memory_reclaimer) {
      MemoryReclaimer::Instance()->RegisterPartition(root);
    }
    if (test_opts.uncap_empty_slot_span_memory) {
      root->UncapEmptySlotSpanMemoryForTesting();
    }
    if (test_opts.set_bucket_distribution) {
      SetDistributionForPartitionRoot(root, GetBucketDistribution());
    }
  }

  std::unique_ptr<PartitionRoot> CreateCustomTestRoot(
      PartitionOptions opts,
      PartitionTestOptions test_opts) {
    PA_CHECK(opts.thread_cache == PartitionOptions::kDisabled);
    auto root = std::make_unique<PartitionRoot>();
    InitializeTestRoot(root.get(), opts, test_opts);
    return root;
  }

  struct PartitionRootCustomDeleter {
    void operator()(PartitionRoot* root) const {
      if (root) {
        // Cleanup the thread cache, especially `g_thread_cache_roots`, to
        // prevent one PartitionRoot per index failure in `ThreadCache::Init()`.
        ThreadCache::SwapForTesting(nullptr,
                                    root->settings_.thread_cache_index);
        root->settings_.with_thread_cache = false;
        if (ThreadCache::IsTombstone()) {
          ThreadCache::RemoveTombstoneForTesting();
        }
      }
    }
  };

  std::unique_ptr<PartitionRoot, PartitionRootCustomDeleter>
  CreateCustomTestRootWithThreadCache(PartitionOptions opts,
                                      PartitionTestOptions test_opts,
                                      size_t thread_cache_index) {
    PA_CHECK(thread_cache_index != 0)
        << "Thread cache index 0 is reserved for PartitionAllocatorForTesting.";
    auto root = std::make_unique<PartitionRoot>();
    opts.thread_cache = PartitionOptions::kEnabled;
    opts.thread_cache_index = thread_cache_index;
    InitializeTestRoot(root.get(), opts, test_opts);
    return std::unique_ptr<PartitionRoot, PartitionRootCustomDeleter>(
        root.release(), PartitionRootCustomDeleter());
  }

  PartitionOptions GetCommonPartitionOptions() {
    PartitionOptions opts;
    opts.eventually_zero_freed_memory = PartitionOptions::kEnabled;
    opts.scheduler_loop_quarantine_global_config = {
        .branch_capacity_in_bytes = std::numeric_limits<size_t>::max(),
        .leak_on_destruction = true,
        .enable_quarantine = true,
    };
    opts.scheduler_loop_quarantine_thread_local_config = {
        .leak_on_destruction = false,
        .enable_quarantine = true,
    };
    return opts;
  }

  void InitializeMainTestAllocators() {
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    PartitionOptions::EnableToggle enable_backup_ref_ptr =
        PartitionOptions::kEnabled;
#endif
#if PA_BUILDFLAG(ENABLE_PKEYS)
    int pkey = PkeyAlloc(UseThreadIsolatedPool() ? 0 : PKEY_DISABLE_WRITE);
    if (pkey != -1) {
      pkey_ = pkey;
    }

    PartitionOptions pkey_opts = GetCommonPartitionOptions();
    pkey_opts.thread_isolation = ThreadIsolationOption(pkey_);
    // We always want to have a pkey allocator initialized_ to make sure that
    // the other pools still work. As part of the initializition, we tag some
    // memory with the new pkey, effectively making it read-only. So there's
    // some potential for breakage that this should catch.
    InitializeTestRoot(pkey_allocator.root(), pkey_opts,
                       PartitionTestOptions{.use_memory_reclaimer = true});

    ThreadIsolationOption thread_isolation_opt;
    if (UseThreadIsolatedPool() && pkey_ != kInvalidPkey) {
      thread_isolation_opt = ThreadIsolationOption(pkey_);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
      // BRP and thread isolated mode use different pools, so they can't be
      // enabled at the same time.
      enable_backup_ref_ptr = PartitionOptions::kDisabled;
#endif
    }
#endif  // PA_BUILDFLAG(ENABLE_PKEYS)

    PartitionOptions opts = GetCommonPartitionOptions();
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    opts.backup_ref_ptr = enable_backup_ref_ptr;
#endif
#if PA_BUILDFLAG(ENABLE_PKEYS)
    opts.thread_isolation = thread_isolation_opt;
#endif
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
    opts.memory_tagging = {
        .enabled = PartitionOptions::kEnabled,
    };
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
    InitializeTestRoot(
        allocator.root(), opts,
        PartitionTestOptions{.use_memory_reclaimer = true,
                             .uncap_empty_slot_span_memory = true,
                             .set_bucket_distribution = true});
  }

  // Actual slot size used for requests of size kTestAllocSize.
  size_t ActualTestAllocSize() const {
    return SizeToBucketSize(kTestAllocSize + ExtraAllocSize(allocator));
  }

  void SetUp() override {
    PartitionRoot::SetSortActiveSlotSpansEnabled(true);
    PartitionAllocGlobalInit(HandleOOM);
    InitializeMainTestAllocators();

    test_bucket_index_ = SizeToIndex(ActualTestAllocSize());
  }

  void TearDown() override {
    allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans |
                                  PurgeFlags::kDiscardUnusedSystemPages);
    PartitionAllocGlobalUninitForTesting();
#if PA_BUILDFLAG(ENABLE_PKEYS)
    if (pkey_ != kInvalidPkey) {
      PkeyFree(pkey_);
    }
#endif
  }

  size_t SizeToIndex(size_t size) const {
    const auto distribution_to_use = GetBucketDistribution();
    return PartitionRoot::SizeToBucketIndex(size, distribution_to_use);
  }

  size_t SizeToBucketSize(size_t size) const {
    const auto index = SizeToIndex(size);
    return PA_UNSAFE_TODO(allocator.root()->buckets_[index]).slot_size;
  }

  static size_t ExtraAllocSize(const PartitionAllocator& allocator) {
    size_t metadata_size = 0;
    // Duplicate the logic from PartitionRoot::Init().
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    if (allocator.root()->brp_enabled()) {
      metadata_size = kInSlotMetadataSizeAdjustment;
    }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    return kExtraAllocSizeWithoutMetadata + metadata_size;
  }

  size_t GetNumPagesPerSlotSpan(size_t size) {
    size_t real_size = size + ExtraAllocSize(allocator);
    size_t bucket_index = SizeToIndex(real_size);
    PartitionRoot::Bucket* bucket =
        PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
    // TODO(tasak): make get_pages_per_slot_span() available at
    // partition_alloc_unittest.cc. Is it allowable to make the code from
    // partition_bucet.cc to partition_bucket.h?
    return (bucket->num_system_pages_per_slot_span +
            (NumSystemPagesPerPartitionPage() - 1)) /
           NumSystemPagesPerPartitionPage();
  }

  const SlotSpan* GetFullSlotSpan(size_t size) {
    size_t real_size = size + ExtraAllocSize(allocator);
    size_t bucket_index = SizeToIndex(real_size);
    PartitionRoot::Bucket* bucket =
        PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
    size_t num_slots =
        (bucket->num_system_pages_per_slot_span * SystemPageSize()) /
        bucket->slot_size;
    UntaggedSlotStart first = UntaggedSlotStart::Unchecked(0);
    UntaggedSlotStart last = UntaggedSlotStart::Unchecked(0);
    size_t i;
    for (i = 0; i < num_slots; ++i) {
      void* ptr = allocator.root()->Alloc(size, type_name);
      EXPECT_TRUE(ptr);
      if (!i) {
        first = SlotStart::Unchecked(ptr).StripTag();
      } else if (i == num_slots - 1) {
        last = SlotStart::Unchecked(ptr).StripTag();
      }
    }
    EXPECT_EQ(SlotSpan::FromSlotStart(first, allocator.root()),
              SlotSpan::FromSlotStart(last, allocator.root()));
    if (bucket->num_system_pages_per_slot_span ==
        NumSystemPagesPerPartitionPage()) {
      EXPECT_EQ(first.value() & PartitionPageBaseMask(),
                last.value() & PartitionPageBaseMask());
    }
    EXPECT_EQ(num_slots, bucket->active_slot_spans_head->num_allocated_slots);
    EXPECT_EQ(nullptr, bucket->active_slot_spans_head->get_freelist_head());
    EXPECT_TRUE(bucket->is_valid());
    EXPECT_TRUE(bucket->active_slot_spans_head !=
                SlotSpan::get_sentinel_slot_span());
    EXPECT_TRUE(bucket->active_slot_spans_head->is_full());
    return bucket->active_slot_spans_head;
  }

  void ClearEmptySlotSpanCache() {
    allocator.root()->DecommitEmptySlotSpansForTesting();
  }

  enum ReturnNullTestMode {
    kPartitionAlloc,
    kPartitionRealloc,
  };

  void DoReturnNullTest(size_t alloc_size, ReturnNullTestMode mode) {
    // TODO(crbug.com/41293809): Where necessary and possible, disable the
    // platform's OOM-killing behavior. OOM-killing makes this test flaky on
    // low-memory devices.
    if (!IsLargeMemoryDevice()) {
      PA_LOG(WARNING)
          << "Skipping test on this device because of crbug.com/678782";
      PA_LOG(FATAL) << "Passed DoReturnNullTest";
    }

    ASSERT_TRUE(SetAddressSpaceLimit());

    // Work out the number of allocations for 6 GB of memory.
    const int num_allocations = (6 * 1024 * 1024) / (alloc_size / 1024);

    void** ptrs = static_cast<void**>(
        allocator.root()->Alloc(num_allocations * sizeof(void*), type_name));
    int i;

    for (i = 0; i < num_allocations; ++i) {
      switch (mode) {
        case kPartitionAlloc: {
          PA_UNSAFE_TODO(ptrs[i]) =
              allocator.root()->Alloc<AllocFlags::kReturnNull>(alloc_size,
                                                               type_name);
          break;
        }
        case kPartitionRealloc: {
          PA_UNSAFE_TODO(ptrs[i]) =
              allocator.root()->Alloc<AllocFlags::kReturnNull>(1, type_name);
          PA_UNSAFE_TODO(ptrs[i]) =
              allocator.root()->Realloc<AllocFlags::kReturnNull>(
                  PA_UNSAFE_TODO(ptrs[i]), alloc_size, type_name);
          break;
        }
      }

      if (!i) {
        EXPECT_TRUE(PA_UNSAFE_TODO(ptrs[0]));
      }
      if (!PA_UNSAFE_TODO(ptrs[i])) {
        PA_UNSAFE_TODO(ptrs[i]) =
            allocator.root()->Alloc<AllocFlags::kReturnNull>(alloc_size,
                                                             type_name);
        EXPECT_FALSE(PA_UNSAFE_TODO(ptrs[i]));
        break;
      }
    }

    // We shouldn't succeed in allocating all 6 GB of memory. If we do, then
    // we're not actually testing anything here.
    EXPECT_LT(i, num_allocations);

    // Free, reallocate and free again each block we allocated. We do this to
    // check that freeing memory also works correctly after a failed allocation.
    for (--i; i >= 0; --i) {
      allocator.root()->Free(PA_UNSAFE_TODO(ptrs[i]));
      PA_UNSAFE_TODO(ptrs[i]) =
          allocator.root()->Alloc<AllocFlags::kReturnNull>(alloc_size,
                                                           type_name);
      EXPECT_TRUE(PA_UNSAFE_TODO(ptrs[i]));
      allocator.root()->Free(PA_UNSAFE_TODO(ptrs[i]));
    }

    allocator.root()->Free(ptrs);

    EXPECT_TRUE(ClearAddressSpaceLimit());
    PA_LOG(FATAL) << "Passed DoReturnNullTest";
  }

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  void RunRefCountReallocSubtest(size_t orig_size, size_t new_size);

  static void SetRefCountForTesting(InSlotMetadata* in_slot_metadata,
                                    InSlotMetadata::CountType ptr_count) {
    InSlotMetadata::CountType old_count =
        in_slot_metadata->count_.load(std::memory_order_relaxed);
    in_slot_metadata->count_.store(
        (old_count & ~InSlotMetadata::kPtrCountMask) |
            (ptr_count & InSlotMetadata::kPtrCountMask),
        std::memory_order_relaxed);
  }

  static InSlotMetadata::CountType GetRefCountForTesting(
      const InSlotMetadata* in_slot_metadata) {
    return in_slot_metadata->count_.load(std::memory_order_relaxed) &
           InSlotMetadata::kPtrCountMask;
  }

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  static void SetUnprotectedRefCountForTesting(
      InSlotMetadata* in_slot_metadata,
      InSlotMetadata::CountType unprotected_ptr_count) {
    InSlotMetadata::CountType old_count =
        in_slot_metadata->count_.load(std::memory_order_relaxed);
    in_slot_metadata->count_.store(
        (old_count & ~InSlotMetadata::kUnprotectedPtrCountMask) |
            (unprotected_ptr_count & InSlotMetadata::kUnprotectedPtrCountMask),
        std::memory_order_relaxed);
  }

  static InSlotMetadata::CountType GetUnprotectedRefCountForTesting(
      const InSlotMetadata* in_slot_metadata) {
    return in_slot_metadata->count_.load(std::memory_order_relaxed) &
           InSlotMetadata::kUnprotectedPtrCountMask;
  }
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
#endif

  PA_NOINLINE PA_MALLOC_FN void* Alloc(size_t size) {
    return allocator.root()->Alloc(size);
  }

  PA_NOINLINE void Free(void* ptr) { allocator.root()->Free(ptr); }

  BucketDistribution GetBucketDistribution() const {
    return GetParam().bucket_distribution;
  }

  bool UseThreadIsolatedPool() const { return GetParam().use_pkey_pool; }
  bool UseBRPPool() const {
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    return allocator.root()->brp_enabled();
#else
    return false;
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  }

  partition_alloc::PartitionAllocatorForTesting allocator;
#if PA_BUILDFLAG(ENABLE_PKEYS)
  partition_alloc::PartitionAllocatorForTesting pkey_allocator;
#endif
  size_t test_bucket_index_;

#if PA_BUILDFLAG(ENABLE_PKEYS)
  int pkey_ = kInvalidPkey;
#endif
};

#if PA_USE_DEATH_TESTS()

class PartitionAllocDeathTest : public PartitionAllocTest {};

INSTANTIATE_TEST_SUITE_P(AlternateTestParams,
                         PartitionAllocDeathTest,
                         testing::ValuesIn(GetPartitionAllocTestParams()));

#endif

namespace {

void FreeFullSlotSpan(PartitionRoot* root, const SlotSpan* slot_span) {
  EXPECT_TRUE(slot_span->is_full());
  size_t size = slot_span->bucket->slot_size;
  size_t num_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      size;
  EXPECT_EQ(num_slots, slot_span->num_allocated_slots);
  uintptr_t address = SlotSpan::ToSlotSpanStart(slot_span, root).value();
  size_t i;
  for (i = 0; i < num_slots; ++i) {
    root->Free(
        UntaggedSlotStart::Unchecked(address).LoadTagFromMemory().ToObject());
    address += size;
  }
  EXPECT_TRUE(slot_span->is_empty());
}

#if PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_CHROMEOS)
bool CheckPageInCore(void* ptr, bool in_core) {
  unsigned char ret = 0;
  EXPECT_EQ(0, mincore(ptr, SystemPageSize(), &ret));
  return in_core == (ret & 1);
}

#define CHECK_PAGE_IN_CORE(ptr, in_core) \
  EXPECT_TRUE(CheckPageInCore(ptr, in_core))
#else
#define CHECK_PAGE_IN_CORE(ptr, in_core) (void)(0)
#endif  // PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_CHROMEOS)

class MockPartitionStatsDumper : public PartitionStatsDumper {
 public:
  MockPartitionStatsDumper() = default;

  void PartitionDumpTotals(const char* partition_name,
                           const PartitionMemoryStats* stats) override {
    EXPECT_GE(stats->total_mmapped_bytes, stats->total_resident_bytes);
    EXPECT_EQ(total_resident_bytes, stats->total_resident_bytes);
    EXPECT_EQ(total_active_bytes, stats->total_active_bytes);
    EXPECT_EQ(total_decommittable_bytes, stats->total_decommittable_bytes);
    EXPECT_EQ(total_discardable_bytes, stats->total_discardable_bytes);
  }

  void PartitionsDumpBucketStats(
      [[maybe_unused]] const char* partition_name,
      const PartitionBucketMemoryStats* stats) override {
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->bucket_slot_size & sizeof(void*));
    bucket_stats.push_back(*stats);
    total_resident_bytes += stats->resident_bytes;
    total_active_bytes += stats->active_bytes;
    total_decommittable_bytes += stats->decommittable_bytes;
    total_discardable_bytes += stats->discardable_bytes;
  }

  bool IsMemoryAllocationRecorded() {
    return total_resident_bytes != 0 && total_active_bytes != 0;
  }

  const PartitionBucketMemoryStats* GetBucketStats(size_t bucket_size) {
    for (auto& stat : bucket_stats) {
      if (stat.bucket_slot_size == bucket_size) {
        return &stat;
      }
    }
    return nullptr;
  }

 private:
  size_t total_resident_bytes = 0;
  size_t total_active_bytes = 0;
  size_t total_decommittable_bytes = 0;
  size_t total_discardable_bytes = 0;

  std::vector<PartitionBucketMemoryStats> bucket_stats;
};

#if PA_BUILDFLAG(IS_APPLE)
// After deallocating the memory, another thread may allocate memory whose
// address region overlaps the deallocated memory's. This sometimes happen
// when running the test on apple os with PartitionAlloc-Everywhere.
// So if `IsManagedByNormalBuckets(address_to_check)` returns true, we
// will also check whether `allocator.root()` allocated the memory or not.
// Regarding IsManagedByDirectMap(), this rarely happens because of allocation
// size. But we should also check who allocates the memory.
bool IsNormalBucketsAllocatedByRoot(uintptr_t address, PartitionRoot* root) {
  partition_alloc::internal::PartitionSuperPageExtentEntry* extent =
      root->first_extent_;
  while (extent != nullptr) {
    uintptr_t super_page =
        partition_alloc::internal::SuperPagesBeginFromExtent(extent);
    uintptr_t super_page_end =
        partition_alloc::internal::SuperPagesEndFromExtent(extent);
    if (super_page <= address && address < super_page_end) {
      return true;
    }
    extent = extent->next;
  }
  return false;
}

bool IsDirectMapAllocatedByRoot(uintptr_t address, PartitionRoot* root) {
  ::partition_alloc::internal::ScopedGuard locker{
      partition_alloc::internal::PartitionRootLock(root)};

  partition_alloc::internal::PartitionDirectMapExtent* extent =
      root->direct_map_list_;
  while (extent != nullptr) {
    uintptr_t super_page = PartitionMetadataPageToSuperPage(
        reinterpret_cast<uintptr_t>(extent) & SystemPageBaseMask(),
        root->MetadataOffset());
    PA_DCHECK(!(super_page & kSuperPageOffsetMask));
    uintptr_t super_page_end = super_page + extent->reservation_size;
    if (super_page <= address && address < super_page_end) {
      return true;
    }
    extent = extent->next_extent;
  }
  return false;
}
#endif  // PA_BUILDFLAG(IS_APPLE)

bool IsManagedByNormalBucketsForTesting(UntaggedAddr address,
                                        PartitionRoot* root) {
  return root->GetReservationOffsetTable().IsManagedByNormalBuckets(address)
#if PA_BUILDFLAG(IS_APPLE)
         && IsNormalBucketsAllocatedByRoot(address.value(), root)
#endif  // PA_BUILDFLAG(IS_APPLE)
      ;
}

bool IsManagedByDirectMapForTesting(UntaggedAddr address, PartitionRoot* root) {
  return root->GetReservationOffsetTable().IsManagedByDirectMap(address)
#if PA_BUILDFLAG(IS_APPLE)
         && IsDirectMapAllocatedByRoot(address.value(), root)
#endif  // PA_BUILDFLAG(IS_APPLE)
      ;
}

bool IsManagedByNormalBucketsOrDirectMapForTesting(UntaggedAddr address,
                                                   PartitionRoot* root) {
  return root->GetReservationOffsetTable().IsManagedByNormalBucketsOrDirectMap(
             address)
#if PA_BUILDFLAG(IS_APPLE)
         && (IsManagedByNormalBucketsForTesting(address, root) ||
             IsManagedByDirectMapForTesting(address, root))
#endif  // PA_BUILDFLAG(IS_APPLE)
      ;
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(AlternateTestParams,
                         PartitionAllocTest,
                         testing::ValuesIn(GetPartitionAllocTestParams()));

class PartitionAllocWithSizedFreeTest : public PartitionAllocTest {
 public:
  void FreePtr(void* ptr, size_t size) {
    GetParam().free_func(allocator.root(), ptr, size, kNoAlignment);
  }
};
INSTANTIATE_TEST_SUITE_P(
    AlternateTestParams,
    PartitionAllocWithSizedFreeTest,
    testing::ValuesIn(GetPartitionAllocWithSizedFreeTestParams()));

class PartitionAllocWithFreeWithSizeAndAlignmentTest
    : public PartitionAllocTest {};
INSTANTIATE_TEST_SUITE_P(
    AlternateTestParams,
    PartitionAllocWithFreeWithSizeAndAlignmentTest,
    testing::ValuesIn(
        GetPartitionAllocWithFreeWithSizeAndAlignmentTestParams()));

// Check that the most basic of allocate / free pairs work.
TEST_P(PartitionAllocWithSizedFreeTest, Basic) {
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[test_bucket_index_]);
  auto* sent_slot_span = SlotSpan::get_sentinel_slot_span();

  EXPECT_FALSE(bucket->empty_slot_spans_head);
  EXPECT_FALSE(bucket->decommitted_slot_spans_head);
  EXPECT_EQ(sent_slot_span, bucket->active_slot_spans_head);
  EXPECT_EQ(nullptr, bucket->active_slot_spans_head->next_slot_span);

  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  EXPECT_EQ(kPointerOffset, UntagPtr(ptr) & PartitionPageOffsetMask());
  // Check that the offset appears to include a guard page.
  EXPECT_EQ(PartitionPageSize() + kPointerOffset,
            UntagPtr(ptr) & kSuperPageOffsetMask);

  FreePtr(ptr, kTestAllocSize);
  // Expect that the last active slot span gets noticed as empty but doesn't get
  // decommitted.
  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_FALSE(bucket->decommitted_slot_spans_head);
}

// Test multiple allocations, and freelist handling.
TEST_P(PartitionAllocTest, MultiAlloc) {
  void* ptr1 = allocator.root()->Alloc(kTestAllocSize, type_name);
  void* ptr2 = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr1);
  EXPECT_TRUE(ptr2);
  ptrdiff_t diff = UntagPtr(ptr2) - UntagPtr(ptr1);
  EXPECT_EQ(static_cast<ptrdiff_t>(ActualTestAllocSize()), diff);

  // Check that we reuse the just-freed slot.
  allocator.root()->Free(ptr2);
  ptr2 = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr2);
  diff = UntagPtr(ptr2) - UntagPtr(ptr1);
  EXPECT_EQ(static_cast<ptrdiff_t>(ActualTestAllocSize()), diff);
  allocator.root()->Free(ptr1);
  ptr1 = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr1);
  diff = UntagPtr(ptr2) - UntagPtr(ptr1);
  EXPECT_EQ(static_cast<ptrdiff_t>(ActualTestAllocSize()), diff);

  void* ptr3 = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr3);
  diff = UntagPtr(ptr3) - UntagPtr(ptr1);
  EXPECT_EQ(static_cast<ptrdiff_t>(ActualTestAllocSize() * 2), diff);

  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr2);
  allocator.root()->Free(ptr3);
}

// Test a bucket with multiple slot spans.
TEST_P(PartitionAllocTest, MultiSlotSpans) {
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[test_bucket_index_]);

  auto* slot_span = GetFullSlotSpan(kTestAllocSize);
  FreeFullSlotSpan(allocator.root(), slot_span);
  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_EQ(SlotSpan::get_sentinel_slot_span(), bucket->active_slot_spans_head);
  EXPECT_EQ(nullptr, slot_span->next_slot_span);
  EXPECT_EQ(0u, slot_span->num_allocated_slots);

  slot_span = GetFullSlotSpan(kTestAllocSize);
  auto* slot_span2 = GetFullSlotSpan(kTestAllocSize);

  EXPECT_EQ(slot_span2, bucket->active_slot_spans_head);
  EXPECT_EQ(nullptr, slot_span2->next_slot_span);
  EXPECT_EQ(SlotSpan::ToSlotSpanStart(slot_span, allocator.root()).value() &
                kSuperPageBaseMask,
            SlotSpan::ToSlotSpanStart(slot_span2, allocator.root()).value() &
                kSuperPageBaseMask);

  // Fully free the non-current slot span. This will leave us with no current
  // active slot span because one is empty and the other is full.
  FreeFullSlotSpan(allocator.root(), slot_span);
  EXPECT_EQ(0u, slot_span->num_allocated_slots);
  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_EQ(SlotSpan::get_sentinel_slot_span(), bucket->active_slot_spans_head);

  // Allocate a new slot span, it should pull from the freelist.
  slot_span = GetFullSlotSpan(kTestAllocSize);
  EXPECT_FALSE(bucket->empty_slot_spans_head);
  EXPECT_EQ(slot_span, bucket->active_slot_spans_head);

  FreeFullSlotSpan(allocator.root(), slot_span);
  FreeFullSlotSpan(allocator.root(), slot_span2);
  EXPECT_EQ(0u, slot_span->num_allocated_slots);
  EXPECT_EQ(0u, slot_span2->num_allocated_slots);
  EXPECT_EQ(0u, slot_span2->num_unprovisioned_slots);
  EXPECT_TRUE(slot_span2->in_empty_cache());
}

// Test some finer aspects of internal slot span transitions.
TEST_P(PartitionAllocTest, SlotSpanTransitions) {
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[test_bucket_index_]);

  auto* slot_span1 = GetFullSlotSpan(kTestAllocSize);
  EXPECT_EQ(slot_span1, bucket->active_slot_spans_head);
  EXPECT_EQ(nullptr, slot_span1->next_slot_span);
  auto* slot_span2 = GetFullSlotSpan(kTestAllocSize);
  EXPECT_EQ(slot_span2, bucket->active_slot_spans_head);
  EXPECT_EQ(nullptr, slot_span2->next_slot_span);

  // Bounce slot_span1 back into the non-full list then fill it up again.
  void* ptr = SlotSpan::ToSlotSpanStart(slot_span1, allocator.root())
                  .AsSlotStart()
                  .LoadTagFromMemory()
                  .ToObject();
  allocator.root()->Free(ptr);
  EXPECT_EQ(slot_span1, bucket->active_slot_spans_head);
  std::ignore = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_EQ(slot_span1, bucket->active_slot_spans_head);
  EXPECT_EQ(slot_span2, bucket->active_slot_spans_head->next_slot_span);

  // Allocating another slot span at this point should cause us to scan over
  // slot_span1 (which is both full and NOT our current slot span), and evict it
  // from the freelist. Older code had a O(n^2) condition due to failure to do
  // this.
  auto* slot_span3 = GetFullSlotSpan(kTestAllocSize);
  EXPECT_EQ(slot_span3, bucket->active_slot_spans_head);
  EXPECT_EQ(nullptr, slot_span3->next_slot_span);

  // Work out a pointer into slot_span2 and free it.
  ptr = SlotSpan::ToSlotSpanStart(slot_span2, allocator.root())
            .AsSlotStart()
            .LoadTagFromMemory()
            .ToObject();
  allocator.root()->Free(ptr);
  // Trying to allocate at this time should cause us to cycle around to
  // slot_span2 and find the recently freed slot.
  void* ptr2 = allocator.root()->Alloc(kTestAllocSize, type_name);
  PA_EXPECT_PTR_EQ(ptr, ptr2);
  EXPECT_EQ(slot_span2, bucket->active_slot_spans_head);
  EXPECT_EQ(slot_span3, slot_span2->next_slot_span);

  // Work out a pointer into slot_span1 and free it. This should pull the slot
  // span back into the list of available slot spans.
  ptr = SlotSpan::ToSlotSpanStart(slot_span1, allocator.root())
            .AsSlotStart()
            .LoadTagFromMemory()
            .ToObject();
  allocator.root()->Free(ptr);
  // This allocation should be satisfied by slot_span1.
  ptr2 = allocator.root()->Alloc(kTestAllocSize, type_name);
  PA_EXPECT_PTR_EQ(ptr, ptr2);
  EXPECT_EQ(slot_span1, bucket->active_slot_spans_head);
  EXPECT_EQ(slot_span2, slot_span1->next_slot_span);

  FreeFullSlotSpan(allocator.root(), slot_span3);
  FreeFullSlotSpan(allocator.root(), slot_span2);
  FreeFullSlotSpan(allocator.root(), slot_span1);

  // Allocating whilst in this state exposed a bug, so keep the test.
  ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  allocator.root()->Free(ptr);
}

// Test that ExtraAllocSize() is exactly what PA takes away from the slot for
// extras.
TEST_P(PartitionAllocTest, ExtraAllocSize) {
  // There is a bucket with a slot size exactly that (asserted below).
  size_t slot_size = 64;
  size_t bucket_index =
      PartitionRoot::SizeToBucketIndex(slot_size, GetBucketDistribution());
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  ASSERT_EQ(bucket->slot_size, slot_size);

  // The first allocation is expected to span exactly the capacity of the slot.
  // The second one should overflow into a higher-size slot, and not fill its
  // capacity.
  size_t requested_size1 = slot_size - ExtraAllocSize(allocator);
  size_t requested_size2 = requested_size1 + 1;
  void* ptr1 = allocator.root()->Alloc(requested_size1);
  void* ptr2 = allocator.root()->Alloc(requested_size2);
  size_t capacity1 = allocator.root()->AllocationCapacityFromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag());
  size_t capacity2 = allocator.root()->AllocationCapacityFromSlotStart(
      SlotStart::Unchecked(ptr2).StripTag());
  EXPECT_EQ(capacity1, requested_size1);
  EXPECT_LT(capacity1, capacity2);
  EXPECT_LT(requested_size2, capacity2);
  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr2);
}

TEST_P(PartitionAllocTest, PreferSlotSpansWithProvisionedEntries) {
  size_t size = SystemPageSize() - ExtraAllocSize(allocator);
  size_t real_size = size + ExtraAllocSize(allocator);
  size_t bucket_index =
      PartitionRoot::SizeToBucketIndex(real_size, GetBucketDistribution());
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  ASSERT_EQ(bucket->slot_size, real_size);
  size_t slots_per_span = bucket->num_system_pages_per_slot_span;

  // Make 10 full slot spans.
  constexpr int kSpans = 10;
  std::vector<std::vector<void*>> allocated_memory_spans(kSpans);
  for (int span_index = 0; span_index < kSpans; span_index++) {
    for (size_t i = 0; i < slots_per_span; i++) {
      allocated_memory_spans[span_index].push_back(
          allocator.root()->Alloc(size));
    }
  }

  // Reverse ordering, since a newly non-full span is placed at the head of the
  // active list.
  for (int span_index = kSpans - 1; span_index >= 0; span_index--) {
    allocator.root()->Free(allocated_memory_spans[span_index].back());
    allocated_memory_spans[span_index].pop_back();
  }

  // Since slot spans are large enough and we freed memory from the end, the
  // slot spans become partially provisioned after PurgeMemory().
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans |
                                PurgeFlags::kDiscardUnusedSystemPages);
  std::vector<const SlotSpan*> active_slot_spans;
  for (auto* span = bucket->active_slot_spans_head; span;
       span = span->next_slot_span) {
    active_slot_spans.push_back(span);
    ASSERT_EQ(span->num_unprovisioned_slots, 1u);
    // But no freelist entries.
    ASSERT_FALSE(span->get_freelist_head());
  }

  // Free one entry in the middle span, creating a freelist entry.
  constexpr size_t kSpanIndex = 5;
  allocator.root()->Free(allocated_memory_spans[kSpanIndex].back());
  allocated_memory_spans[kSpanIndex].pop_back();

  ASSERT_TRUE(active_slot_spans[kSpanIndex]->get_freelist_head());
  ASSERT_FALSE(bucket->active_slot_spans_head->get_freelist_head());

  // It must come from the middle slot span even though the first one has
  // unprovisioned space.
  void* new_ptr = allocator.root()->Alloc(size);

  // Comes from the middle slot span, since it has a freelist entry.
  auto* new_active_slot_span = active_slot_spans[kSpanIndex];
  ASSERT_FALSE(new_active_slot_span->get_freelist_head());

  // The middle slot span was moved to the front.
  active_slot_spans.erase(active_slot_spans.begin() + kSpanIndex);
  active_slot_spans.insert(active_slot_spans.begin(), new_active_slot_span);

  // Check slot span ordering.
  int index = 0;
  for (auto* span = bucket->active_slot_spans_head; span;
       span = span->next_slot_span) {
    EXPECT_EQ(span, active_slot_spans[index]);
    index++;
  }
  EXPECT_EQ(index, kSpans);

  allocator.root()->Free(new_ptr);
  for (int span_index = 0; span_index < kSpans; span_index++) {
    for (void* ptr : allocated_memory_spans[span_index]) {
      allocator.root()->Free(ptr);
    }
  }
}

// Test some corner cases relating to slot span transitions in the internal
// free slot span list metadata bucket.
TEST_P(PartitionAllocTest, FreeSlotSpanListSlotSpanTransitions) {
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[test_bucket_index_]);

  size_t num_to_fill_free_list_slot_span =
      PartitionPageSize() / (sizeof(SlotSpan) + ExtraAllocSize(allocator));
  // The +1 is because we need to account for the fact that the current slot
  // span never gets thrown on the freelist.
  ++num_to_fill_free_list_slot_span;
  auto slot_spans =
      std::make_unique<const SlotSpan*[]>(num_to_fill_free_list_slot_span);

  size_t i;
  for (i = 0; i < num_to_fill_free_list_slot_span; ++i) {
    PA_UNSAFE_TODO(slot_spans[i]) = GetFullSlotSpan(kTestAllocSize);
  }
  EXPECT_EQ(PA_UNSAFE_TODO(slot_spans[num_to_fill_free_list_slot_span - 1]),
            bucket->active_slot_spans_head);
  for (i = 0; i < num_to_fill_free_list_slot_span; ++i) {
    FreeFullSlotSpan(allocator.root(), PA_UNSAFE_TODO(slot_spans[i]));
  }
  EXPECT_EQ(SlotSpan::get_sentinel_slot_span(), bucket->active_slot_spans_head);
  EXPECT_TRUE(bucket->empty_slot_spans_head);

  // Allocate / free in a different bucket size so we get control of a
  // different free slot span list. We need two slot spans because one will be
  // the last active slot span and not get freed.
  auto* slot_span1 = GetFullSlotSpan(kTestAllocSize * 2);
  auto* slot_span2 = GetFullSlotSpan(kTestAllocSize * 2);
  FreeFullSlotSpan(allocator.root(), slot_span1);
  FreeFullSlotSpan(allocator.root(), slot_span2);

  for (i = 0; i < num_to_fill_free_list_slot_span; ++i) {
    PA_UNSAFE_TODO(slot_spans[i]) = GetFullSlotSpan(kTestAllocSize);
  }
  EXPECT_EQ(PA_UNSAFE_TODO(slot_spans[num_to_fill_free_list_slot_span - 1]),
            bucket->active_slot_spans_head);

  for (i = 0; i < num_to_fill_free_list_slot_span; ++i) {
    FreeFullSlotSpan(allocator.root(), PA_UNSAFE_TODO(slot_spans[i]));
  }
  EXPECT_EQ(SlotSpan::get_sentinel_slot_span(), bucket->active_slot_spans_head);
  EXPECT_TRUE(bucket->empty_slot_spans_head);
}

// Test a large series of allocations that cross more than one underlying
// super page.
TEST_P(PartitionAllocTest, MultiPageAllocs) {
  size_t num_pages_per_slot_span = GetNumPagesPerSlotSpan(kTestAllocSize);
  // 1 super page has 2 guard partition pages and a tag bitmap.
  size_t num_slot_spans_needed =
      (NumPartitionPagesPerSuperPage() - 2) / num_pages_per_slot_span;

  // We need one more slot span in order to cross super page boundary.
  ++num_slot_spans_needed;

  EXPECT_GT(num_slot_spans_needed, 1u);
  auto slot_spans = std::make_unique<const SlotSpan*[]>(num_slot_spans_needed);
  uintptr_t first_super_page_base = 0;
  size_t i;
  for (i = 0; i < num_slot_spans_needed; ++i) {
    PA_UNSAFE_TODO(slot_spans[i]) = GetFullSlotSpan(kTestAllocSize);
    uintptr_t slot_span_start =
        SlotSpan::ToSlotSpanStart(PA_UNSAFE_TODO(slot_spans[i]),
                                  allocator.root())
            .value();
    if (!i) {
      first_super_page_base = slot_span_start & kSuperPageBaseMask;
    }
    if (i == num_slot_spans_needed - 1) {
      uintptr_t second_super_page_base = slot_span_start & kSuperPageBaseMask;
      uintptr_t second_super_page_offset =
          slot_span_start & kSuperPageOffsetMask;
      EXPECT_FALSE(second_super_page_base == first_super_page_base);
      // Check that we allocated a guard page and the reserved tag bitmap for
      // the second page.
      EXPECT_EQ(PartitionPageSize(), second_super_page_offset);
    }
  }
  for (i = 0; i < num_slot_spans_needed; ++i) {
    FreeFullSlotSpan(allocator.root(), PA_UNSAFE_TODO(slot_spans[i]));
  }
}

// Test the generic allocation functions that can handle arbitrary sizes and
// reallocing etc.
TEST_P(PartitionAllocTest, Alloc) {
  void* ptr = allocator.root()->Alloc(1, type_name);
  EXPECT_TRUE(ptr);
  allocator.root()->Free(ptr);
  ptr =
      allocator.root()->Alloc(BucketIndexLookup::kMaxBucketSize + 1, type_name);
  EXPECT_TRUE(ptr);
  allocator.root()->Free(ptr);

  // To make both alloc(x + 1) and alloc(x + kSmallestBucket) to allocate from
  // the same bucket, partition_alloc::internal::base::bits::AlignUp(1 + x +
  // ExtraAllocSize(allocator), kAlignment)
  // == partition_alloc::internal::base::bits::AlignUp(kSmallestBucket + x +
  // ExtraAllocSize(allocator), kAlignment), because slot_size is multiples of
  // kAlignment. So (x + ExtraAllocSize(allocator)) must be multiples of
  // kAlignment. x =
  // partition_alloc::internal::base::bits::AlignUp(ExtraAllocSize(allocator),
  // kAlignment) - ExtraAllocSize(allocator);
  size_t base_size = partition_alloc::internal::base::bits::AlignUp(
                         ExtraAllocSize(allocator), kAlignment) -
                     ExtraAllocSize(allocator);
  ptr = allocator.root()->Alloc(base_size + 1, type_name);
  EXPECT_TRUE(ptr);
  void* orig_ptr = ptr;
  char* char_ptr = static_cast<char*>(ptr);
  *char_ptr = 'A';

  // Change the size of the realloc, remaining inside the same bucket.
  void* new_ptr = allocator.root()->Realloc(ptr, base_size + 2, type_name);
  PA_EXPECT_PTR_EQ(ptr, new_ptr);
  new_ptr = allocator.root()->Realloc(ptr, base_size + 1, type_name);
  PA_EXPECT_PTR_EQ(ptr, new_ptr);
  new_ptr = allocator.root()->Realloc(
      ptr, base_size + BucketIndexLookup::kMinBucketSize, type_name);
  PA_EXPECT_PTR_EQ(ptr, new_ptr);

  // Change the size of the realloc, switching buckets_.
  new_ptr = allocator.root()->Realloc(
      ptr, base_size + BucketIndexLookup::kMinBucketSize + 1, type_name);
  PA_EXPECT_PTR_NE(new_ptr, ptr);
  // Check that the realloc copied correctly.
  char* new_char_ptr = static_cast<char*>(new_ptr);
  EXPECT_EQ(*new_char_ptr, 'A');
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  // Subtle: this checks for an old bug where we copied too much from the
  // source of the realloc. The condition can be detected by a trashing of
  // the uninitialized value in the space of the upsized allocation.
  EXPECT_EQ(kUninitializedByte,
            static_cast<unsigned char>(PA_UNSAFE_TODO(
                *(new_char_ptr + BucketIndexLookup::kMinBucketSize))));
#endif
  *new_char_ptr = 'B';
  // The realloc moved. To check that the old allocation was freed, we can
  // do an alloc of the old allocation size and check that the old allocation
  // address is at the head of the freelist and reused.
  void* reused_ptr = allocator.root()->Alloc(base_size + 1, type_name);
  PA_EXPECT_PTR_EQ(reused_ptr, orig_ptr);
  allocator.root()->Free(reused_ptr);

  // Downsize the realloc.
  ptr = new_ptr;
  new_ptr = allocator.root()->Realloc(ptr, base_size + 1, type_name);
  PA_EXPECT_PTR_EQ(new_ptr, orig_ptr);
  new_char_ptr = static_cast<char*>(new_ptr);
  EXPECT_EQ(*new_char_ptr, 'B');
  *new_char_ptr = 'C';

  // Upsize the realloc to outside the partition.
  ptr = new_ptr;
  new_ptr = allocator.root()->Realloc(
      ptr, BucketIndexLookup::kMaxBucketSize + 1, type_name);
  PA_EXPECT_PTR_NE(new_ptr, ptr);
  new_char_ptr = static_cast<char*>(new_ptr);
  EXPECT_EQ(*new_char_ptr, 'C');
  *new_char_ptr = 'D';

  // Upsize and downsize the realloc, remaining outside the partition.
  ptr = new_ptr;
  new_ptr = allocator.root()->Realloc(
      ptr, BucketIndexLookup::kMaxBucketSize * 10, type_name);
  new_char_ptr = static_cast<char*>(new_ptr);
  EXPECT_EQ(*new_char_ptr, 'D');
  *new_char_ptr = 'E';
  ptr = new_ptr;
  new_ptr = allocator.root()->Realloc(
      ptr, BucketIndexLookup::kMaxBucketSize * 2, type_name);
  new_char_ptr = static_cast<char*>(new_ptr);
  EXPECT_EQ(*new_char_ptr, 'E');
  *new_char_ptr = 'F';

  // Downsize the realloc to inside the partition.
  ptr = new_ptr;
  new_ptr = allocator.root()->Realloc(ptr, base_size + 1, type_name);
  PA_EXPECT_PTR_NE(new_ptr, ptr);
  PA_EXPECT_PTR_EQ(new_ptr, orig_ptr);
  new_char_ptr = static_cast<char*>(new_ptr);
  EXPECT_EQ(*new_char_ptr, 'F');

  allocator.root()->Free(new_ptr);
}

// Test the generic allocation functions can handle some specific sizes of
// interest.
TEST_P(PartitionAllocWithSizedFreeTest, AllocSizes) {
  {
    void* ptr = allocator.root()->Alloc(0, type_name);
    EXPECT_TRUE(ptr);
    FreePtr(ptr, 0);
  }

  {
    // PartitionPageSize() is interesting because it results in just one
    // allocation per page, which tripped up some corner cases.
    const size_t size = PartitionPageSize() - ExtraAllocSize(allocator);
    void* ptr = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr);
    void* ptr2 = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr2);
    FreePtr(ptr, size);
    // Should be freeable at this point.
    auto* slot_span = SlotSpan::FromSlotStart(
        SlotStart::Unchecked(ptr).StripTag(), allocator.root());
    EXPECT_TRUE(slot_span->in_empty_cache());
    FreePtr(ptr2, size);
  }

  // TODO(casey.smalley@arm.com): test expects a single slot-span for each
  // allocation, but under 64k pages the requested size is 1MiB which
  // instead is served by a direct map.
#if !(PA_BUILDFLAG(IS_LINUX) && PA_BUILDFLAG(PA_ARCH_CPU_ARM64))
  {
    // Single-slot slot span size.
    const size_t size =
        PartitionPageSize() * kMaxPartitionPagesPerRegularSlotSpan + 1;

    void* ptr = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr);
    PA_UNSAFE_TODO(memset(ptr, 'A', size));
    void* ptr2 = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr2);
    void* ptr3 = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr3);
    void* ptr4 = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr4);

    auto* slot_span = SlotSpan::FromSlotStart(

        SlotStart::Unchecked(ptr).StripTag());
    auto* slot_span2 =
        SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr3).StripTag());
    EXPECT_NE(slot_span, slot_span2);

    FreePtr(ptr, size);
    FreePtr(ptr3, size);
    FreePtr(ptr2, size);
    // Should be freeable at this point.
    EXPECT_TRUE(slot_span->in_empty_cache());
    EXPECT_EQ(0u, slot_span->num_allocated_slots);
    EXPECT_EQ(0u, slot_span->num_unprovisioned_slots);
    void* new_ptr_1 = allocator.root()->Alloc(size, type_name);
    PA_EXPECT_PTR_EQ(ptr2, new_ptr_1);
    void* new_ptr_2 = allocator.root()->Alloc(size, type_name);
    PA_EXPECT_PTR_EQ(ptr3, new_ptr_2);

    FreePtr(new_ptr_1, size);
    FreePtr(new_ptr_2, size);
    FreePtr(ptr4, size);

#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    // |SlotSpan::Free| must poison the slot's contents with
    // |kFreedByte|.
    EXPECT_EQ(
        kFreedByte,
        *(PA_UNSAFE_TODO(static_cast<unsigned char*>(new_ptr_1) + (size - 1))));
#endif
  }
#endif  // !(PA_BUILDFLAG(IS_LINUX) && PA_BUILDFLAG(PA_ARCH_CPU_ARM64))

  // Can we allocate a massive (128MB) size?
  // Add +1, to test for cookie writing alignment issues.
  // Test this only if the device has enough memory or it might fail due
  // to OOM.
  if (IsLargeMemoryDevice()) {
    constexpr size_t kSize = 128 * 1024 * 1024 + 1;
    void* ptr = allocator.root()->Alloc(kSize, type_name);
    FreePtr(ptr, kSize);
  }

  {
    // Check a more reasonable, but still direct mapped, size.
    // Chop a system page and a byte off to test for rounding errors.
    size_t size = 20 * 1024 * 1024;
    ASSERT_GT(size, BucketIndexLookup::kMaxBucketSize);
    size -= SystemPageSize();
    size -= 1;
    void* ptr = allocator.root()->Alloc(size, type_name);
    char* char_ptr = static_cast<char*>(ptr);
    *(PA_UNSAFE_TODO(char_ptr + (size - 1))) = 'A';
    FreePtr(ptr, size);

    // Can we free null?
    FreePtr(nullptr, size);

    // Do we correctly get a null for a failed allocation?
    EXPECT_EQ(nullptr, allocator.root()->Alloc<AllocFlags::kReturnNull>(
                           3u * 1024 * 1024 * 1024, type_name));
    EXPECT_EQ(nullptr, allocator.root()->AlignedAlloc<AllocFlags::kReturnNull>(
                           64, 3u * 1024 * 1024 * 1024));
    EXPECT_EQ(nullptr, allocator.root()->Realloc<AllocFlags::kReturnNull>(
                           nullptr, 3u * 1024 * 1024 * 1024, type_name));
  }
}

// Test that we can fetch the real allocated size after an allocation.
TEST_P(PartitionAllocTest, AllocGetSizeAndStart) {
  void* ptr;
  size_t requested_size, actual_capacity, predicted_capacity;

  // Allocate something small.
  requested_size = 511 - ExtraAllocSize(allocator);
  predicted_capacity =
      allocator.root()->AllocationCapacityFromRequestedSize(requested_size);
  ptr = allocator.root()->Alloc(requested_size, type_name);
  EXPECT_TRUE(ptr);
  SlotStart slot_start = SlotStart::Unchecked(ptr);
  actual_capacity =
      allocator.root()->AllocationCapacityFromSlotStart(slot_start.StripTag());
  EXPECT_EQ(predicted_capacity, actual_capacity);
  EXPECT_LT(requested_size, actual_capacity);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (UseBRPPool()) {
    UntaggedAddr address = tagging::StripTag(ptr);
    for (size_t offset = 0; offset < requested_size; ++offset) {
      EXPECT_EQ(SlotAddressAndSize::FromBRPPool(address + offset).slot_start,
                slot_start.StripTag());
    }
  }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  allocator.root()->Free(ptr);

  // Allocate a size that should be a perfect match for a bucket, because it
  // is an exact power of 2.
  requested_size = (256 * 1024) - ExtraAllocSize(allocator);
  predicted_capacity =
      allocator.root()->AllocationCapacityFromRequestedSize(requested_size);
  ptr = allocator.root()->Alloc(requested_size, type_name);
  EXPECT_TRUE(ptr);
  slot_start = SlotStart::Unchecked(ptr);
  actual_capacity =
      allocator.root()->AllocationCapacityFromSlotStart(slot_start.StripTag());
  EXPECT_EQ(predicted_capacity, actual_capacity);
  EXPECT_EQ(requested_size, actual_capacity);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (UseBRPPool()) {
    UntaggedAddr address = tagging::StripTag(ptr);
    for (size_t offset = 0; offset < requested_size; offset += 877) {
      EXPECT_EQ(SlotAddressAndSize::FromBRPPool(address + offset).slot_start,
                slot_start.StripTag());
    }
  }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  allocator.root()->Free(ptr);

  // Allocate a size that is a system page smaller than a bucket.
  // AllocationCapacityFromSlotStart() should return a larger size than we asked
  // for now.
  size_t num = 64;
  while (num * SystemPageSize() >= 1024 * 1024) {
    num /= 2;
  }
  requested_size =
      num * SystemPageSize() - SystemPageSize() - ExtraAllocSize(allocator);
  predicted_capacity =
      allocator.root()->AllocationCapacityFromRequestedSize(requested_size);
  ptr = allocator.root()->Alloc(requested_size, type_name);
  EXPECT_TRUE(ptr);
  slot_start = SlotStart::Unchecked(ptr);
  actual_capacity =
      allocator.root()->AllocationCapacityFromSlotStart(slot_start.StripTag());
  EXPECT_EQ(predicted_capacity, actual_capacity);
  EXPECT_EQ(requested_size + SystemPageSize(), actual_capacity);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (UseBRPPool()) {
    UntaggedAddr address = tagging::StripTag(ptr);
    for (size_t offset = 0; offset < requested_size; offset += 4999) {
      EXPECT_EQ(SlotAddressAndSize::FromBRPPool(address + offset).slot_start,
                slot_start.StripTag());
    }
  }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  allocator.root()->Free(ptr);

  // Allocate the maximum allowed bucketed size.
  requested_size =
      BucketIndexLookup::kMaxBucketSize - ExtraAllocSize(allocator);
  predicted_capacity =
      allocator.root()->AllocationCapacityFromRequestedSize(requested_size);
  ptr = allocator.root()->Alloc(requested_size, type_name);
  EXPECT_TRUE(ptr);
  slot_start = SlotStart::Unchecked(ptr);
  actual_capacity =
      allocator.root()->AllocationCapacityFromSlotStart(slot_start.StripTag());
  EXPECT_EQ(predicted_capacity, actual_capacity);
  EXPECT_EQ(requested_size, actual_capacity);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (UseBRPPool()) {
    UntaggedAddr address = tagging::StripTag(ptr);
    for (size_t offset = 0; offset < requested_size; offset += 4999) {
      EXPECT_EQ(SlotAddressAndSize::FromBRPPool(address + offset).slot_start,
                slot_start.StripTag());
    }
  }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

  // Check that we can write at the end of the reported size too.
  char* char_ptr = static_cast<char*>(ptr);
  *(PA_UNSAFE_TODO(char_ptr + (actual_capacity - 1))) = 'A';
  allocator.root()->Free(ptr);

  // Allocate something very large, and uneven.
  if (IsLargeMemoryDevice()) {
    requested_size = 128 * 1024 * 1024 - 33;
    predicted_capacity =
        allocator.root()->AllocationCapacityFromRequestedSize(requested_size);
    ptr = allocator.root()->Alloc(requested_size, type_name);
    EXPECT_TRUE(ptr);
    slot_start = SlotStart::Unchecked(ptr);
    actual_capacity = allocator.root()->AllocationCapacityFromSlotStart(
        slot_start.StripTag());
    EXPECT_EQ(predicted_capacity, actual_capacity);

    EXPECT_LT(requested_size, actual_capacity);

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    if (UseBRPPool()) {
      UntaggedAddr address = tagging::StripTag(ptr);
      for (size_t offset = 0; offset < requested_size; offset += 16111) {
        EXPECT_EQ(SlotAddressAndSize::FromBRPPool(address + offset).slot_start,
                  slot_start.StripTag());
      }
    }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    allocator.root()->Free(ptr);
  }

  // Too large allocation.
  requested_size = MaxAllocationSize() + 1;
  predicted_capacity =
      allocator.root()->AllocationCapacityFromRequestedSize(requested_size);
  EXPECT_EQ(requested_size, predicted_capacity);
}

TEST_P(PartitionAllocTest, AllocationCapacityFromRequestedSizeMaxNonOverflow) {
  // The largest size that does not overflow when adding extras (equals
  // `size_t::max()` when `extras_size == 0`) is returned unchanged.
  const size_t max_non_overflow =
      std::numeric_limits<size_t>::max() - ExtraAllocSize(allocator);
  EXPECT_EQ(
      allocator.root()->AllocationCapacityFromRequestedSize(max_non_overflow),
      max_non_overflow);
}

TEST_P(PartitionAllocTest, AllowGigaAllocationsLimits) {
  // Normal root:
  EXPECT_FALSE(allocator.root()->allow_giga_allocations());
  EXPECT_EQ(allocator.root()->GetMaxAllocationSize<AllocFlags::kNone>(),
            MaxAllocationSize());
  EXPECT_EQ(allocator.root()
                ->GetMaxAllocationSize<AllocFlags::kAllowGigaAllocations>(),
            MaxAllocationSize());
  EXPECT_EQ(allocator.root()->GetMaxAllocationSize<AllocFlags::kNone>(),
            MaxAllocationSize());
  EXPECT_EQ(allocator.root()
                ->GetMaxAllocationSize<AllocFlags::kAllowGigaAllocations>(),
            MaxAllocationSize());

  void* ptr = allocator.root()->Alloc<AllocFlags::kReturnNull>(
      MaxAllocationSize() + 1, type_name);
  EXPECT_EQ(ptr, nullptr);

  ptr =
      allocator.root()
          ->Alloc<AllocFlags::kReturnNull | AllocFlags::kAllowGigaAllocations>(
              MaxAllocationSize() + 1, type_name);
  EXPECT_EQ(ptr, nullptr);

  // Root configured with allow_giga_allocations:
  PartitionOptions opts;
  opts.allow_giga_allocations = PartitionOptions::kAllowed;
  partition_alloc::PartitionAllocatorForTesting giga_allocator(opts);
  SetDistributionForPartitionRoot(giga_allocator.root(),
                                  GetBucketDistribution());

  EXPECT_TRUE(giga_allocator.root()->allow_giga_allocations());
  // Normal allocations do the normal constexpr limit check:
  EXPECT_EQ(giga_allocator.root()->GetMaxAllocationSize<AllocFlags::kNone>(),
            MaxAllocationSize());

  // Only with kAllowGigaAllocations does it return the larger limit:
  EXPECT_EQ(giga_allocator.root()
                ->GetMaxAllocationSize<AllocFlags::kAllowGigaAllocations>(),
            MaxGigaAllocationSize());

  // Normal allocation in giga root is rejected at MaxAllocationSize() + 1:
  ptr = giga_allocator.root()->Alloc<AllocFlags::kReturnNull>(
      MaxAllocationSize() + 1, type_name);
  EXPECT_EQ(ptr, nullptr);

  // Allocation with kAllowGigaAllocations exceeding MaxGigaAllocationSize()
  // is rejected:
  ptr =
      giga_allocator.root()
          ->Alloc<AllocFlags::kReturnNull | AllocFlags::kAllowGigaAllocations>(
              MaxGigaAllocationSize() + 1, type_name);
  EXPECT_EQ(ptr, nullptr);

  // Realloc in normal root with kAllowGigaAllocations > MaxAllocationSize():
  EXPECT_EQ(allocator.root()
                ->Realloc<AllocFlags::kReturnNull |
                          AllocFlags::kAllowGigaAllocations>(
                    nullptr, MaxAllocationSize() + 1, type_name),
            nullptr);

  // Realloc in giga root without flag > MaxAllocationSize():
  EXPECT_EQ(giga_allocator.root()->Realloc<AllocFlags::kReturnNull>(
                nullptr, MaxAllocationSize() + 1, type_name),
            nullptr);

  // Realloc in giga root with flag > MaxGigaAllocationSize():
  EXPECT_EQ(giga_allocator.root()
                ->Realloc<AllocFlags::kReturnNull |
                          AllocFlags::kAllowGigaAllocations>(
                    nullptr, MaxGigaAllocationSize() + 1, type_name),
            nullptr);

  // AlignedAlloc in normal root with flag > MaxAllocationSize():
  EXPECT_EQ(allocator.root()
                ->AlignedAlloc<AllocFlags::kReturnNull |
                               AllocFlags::kAllowGigaAllocations>(
                    64, MaxAllocationSize() + 1),
            nullptr);

  // AlignedAlloc in giga root without flag > MaxAllocationSize():
  EXPECT_EQ(giga_allocator.root()->AlignedAlloc<AllocFlags::kReturnNull>(
                64, MaxAllocationSize() + 1),
            nullptr);

  // AlignedAlloc in giga root with flag > MaxGigaAllocationSize():
  EXPECT_EQ(giga_allocator.root()
                ->AlignedAlloc<AllocFlags::kReturnNull |
                               AllocFlags::kAllowGigaAllocations>(
                    64, MaxGigaAllocationSize() + 1),
            nullptr);
}

#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
TEST_P(PartitionAllocTest, AllowGigaAllocationsAllocation) {
  PartitionOptions opts;
  opts.allow_giga_allocations = PartitionOptions::kAllowed;
  partition_alloc::PartitionAllocatorForTesting giga_allocator(opts);
  SetDistributionForPartitionRoot(giga_allocator.root(),
                                  GetBucketDistribution());

  // Allocate more than MaxAllocationSize() (which is (1UL << 31) -
  // kSuperPageSize). Use SystemPageSize() increments so that in-place
  // DirectMap realloc succeeds without a 2 GiB memcpy.
  const size_t size =
      static_cast<size_t>(MaxAllocationSize()) + SystemPageSize();
  void* ptr =
      giga_allocator.root()
          ->Alloc<AllocFlags::kReturnNull | AllocFlags::kAllowGigaAllocations>(
              size, type_name);
  ASSERT_TRUE(ptr);
  *static_cast<char*>(ptr) = 0x42;
  EXPECT_EQ(*static_cast<char*>(ptr), 0x42);

  // Realloc in-place to an even larger size:
  const size_t new_size = size + SystemPageSize();
  void* new_ptr = giga_allocator.root()
                      ->Realloc<AllocFlags::kReturnNull |
                                AllocFlags::kAllowGigaAllocations>(
                          ptr, new_size, type_name);
  ASSERT_TRUE(new_ptr);
  EXPECT_EQ(new_ptr, ptr);
  EXPECT_EQ(*static_cast<char*>(new_ptr), 0x42);
  giga_allocator.root()->Free(new_ptr);

  // Realloc from a small allocation to > MaxAllocationSize() (relocating):
  void* small_ptr = giga_allocator.root()->Alloc(SystemPageSize(), type_name);
  ASSERT_TRUE(small_ptr);
  *static_cast<char*>(small_ptr) = 0x43;
  void* grown_ptr = giga_allocator.root()
                        ->Realloc<AllocFlags::kReturnNull |
                                  AllocFlags::kAllowGigaAllocations>(
                            small_ptr, size, type_name);
  ASSERT_TRUE(grown_ptr);
  EXPECT_EQ(*static_cast<char*>(grown_ptr), 0x43);
  giga_allocator.root()->Free(grown_ptr);

  // AlignedAlloc more than MaxAllocationSize():
  void* aligned_ptr = giga_allocator.root()
                          ->AlignedAlloc<AllocFlags::kReturnNull |
                                         AllocFlags::kAllowGigaAllocations>(
                              PartitionPageSize(), size);
  ASSERT_TRUE(aligned_ptr);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(aligned_ptr) % PartitionPageSize(), 0u);
  giga_allocator.root()->Free(aligned_ptr);

  // Allocate up to MaxGigaAllocationSize() with kAllowGigaAllocations:
  void* max_giga_ptr =
      giga_allocator.root()
          ->Alloc<AllocFlags::kReturnNull | AllocFlags::kAllowGigaAllocations>(
              MaxGigaAllocationSize(), type_name);
  if (max_giga_ptr) {
    *static_cast<char*>(max_giga_ptr) = 0x5a;
    EXPECT_EQ(*static_cast<char*>(max_giga_ptr), 0x5a);
    giga_allocator.root()->Free(max_giga_ptr);
  }
}
#endif

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
TEST_P(PartitionAllocTest, MTEProtectsFreedPtr) {
  // This test checks that Arm's memory tagging extension (MTE) is correctly
  // protecting freed pointers.
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    // This test won't pass without MTE support.
    GTEST_SKIP();
  }

  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kSynchronous);
  ASSERT_TRUE(GetMemoryTaggingModeForCurrentThread() !=
              TagViolationReportingMode::kDisabled)
      << "Test was built with MTE enabled and the CPU supports it, but MTE is "
         "currently disabled in the device.";

  // Create an arbitrarily-sized small allocation.
  size_t alloc_size = 64 - ExtraAllocSize(allocator);
  uint64_t* ptr1 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  EXPECT_TRUE(ptr1);

  // Invalidate the pointer by freeing it.
  allocator.root()->Free(ptr1);

  // When we immediately reallocate a pointer, we should see the same allocation
  // slot but with a different tag (PA_EXPECT_PTR_EQ ignores the MTE tag).
  uint64_t* ptr2 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  PA_EXPECT_PTR_EQ(ptr1, ptr2);
  // The different tag bits mean that ptr1 is not the same as ptr2.
  EXPECT_NE(ptr1, ptr2);

  // When we free again, we expect a new tag for that area that's different from
  // ptr2.
  allocator.root()->Free(ptr2);
  uint64_t* ptr3 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  PA_EXPECT_PTR_EQ(ptr2, ptr3);
  EXPECT_NE(ptr2, ptr3);

  // We don't check anything about ptr3, but we do clean it up to avoid DCHECKs.
  allocator.root()->Free(ptr3);
}

TEST_P(PartitionAllocTest, MTEProtectsFreedPtrViaSchedulerLoopQuarantine) {
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    // This test won't pass on systems without MTE.
    GTEST_SKIP();
  }

  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kSynchronous);
  ASSERT_TRUE(GetMemoryTaggingModeForCurrentThread() !=
              TagViolationReportingMode::kDisabled)
      << "Test was built with MTE enabled and the CPU supports it, but MTE is "
         "currently disabled in the device.";

  internal::ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch(
      allocator.root());

  size_t alloc_size = 64 - ExtraAllocSize(allocator);
  uint64_t* ptr1 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  EXPECT_TRUE(ptr1);

  allocator.root()->Free<FreeFlags::kSchedulerLoopQuarantine>(ptr1);
  EXPECT_TRUE(branch.IsQuarantined(ptr1));
  branch.Purge();

  // When we reallocate after purging from quarantine, we expect the same memory
  // slot to be reused but with a different MTE tag.
  uint64_t* ptr2 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  PA_EXPECT_PTR_EQ(ptr1, ptr2);
  EXPECT_NE(ptr1, ptr2);

  allocator.root()->Free(ptr2);
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
TEST_P(PartitionAllocTest, IsPtrWithinSameAlloc) {
  if (!UseBRPPool()) {
    return;
  }

  const size_t kMinReasonableTestSize =
      partition_alloc::internal::base::bits::AlignUp(
          ExtraAllocSize(allocator) + 1, kAlignment);
  ASSERT_GT(kMinReasonableTestSize, ExtraAllocSize(allocator));
  const size_t kSizes[] = {
      kMinReasonableTestSize,
      256,
      SystemPageSize(),
      PartitionPageSize(),
      MaxRegularSlotSpanSize(),
      MaxRegularSlotSpanSize() + 1,
      MaxRegularSlotSpanSize() + SystemPageSize(),
      MaxRegularSlotSpanSize() + PartitionPageSize(),
      BucketIndexLookup::kMaxBucketSize,
      BucketIndexLookup::kMaxBucketSize + 1,
      BucketIndexLookup::kMaxBucketSize + SystemPageSize(),
      BucketIndexLookup::kMaxBucketSize + PartitionPageSize(),
      kSuperPageSize};
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
  constexpr size_t kFarFarAwayDelta = 512 * kGiB;
#else
  constexpr size_t kFarFarAwayDelta = kGiB;
#endif
  for (size_t size : kSizes) {
    size_t requested_size = size - ExtraAllocSize(allocator);
    // For regular slot-span allocations, confirm the size fills the entire
    // slot. Otherwise the test would be ineffective, as PartitionAlloc has no
    // ability to check against the actual allocated size.
    // Single-slot slot-spans and direct map don't have that problem.
    if (size <= MaxRegularSlotSpanSize()) {
      ASSERT_EQ(requested_size,
                allocator.root()->AllocationCapacityFromRequestedSize(
                    requested_size));
    }

    constexpr size_t kNumRepeats = 3;
    void* ptrs[kNumRepeats];
    for (void*& ptr : ptrs) {
      ptr = allocator.root()->Alloc(requested_size, type_name);
      // Double check.
      if (size <= MaxRegularSlotSpanSize()) {
        SlotStart slot_start = SlotStart::Unchecked(ptr);
        EXPECT_EQ(requested_size,
                  allocator.root()->AllocationCapacityFromSlotStart(
                      slot_start.StripTag()));
      }

      UntaggedAddr address = tagging::StripTag(ptr);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address,
                                              address - kFarFarAwayDelta, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(
          IsPtrWithinSameAllocInBRPPool(address, address - kSuperPageSize, 0u),
          PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address, address - 1, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address, address, 0u),
                PtrPosWithinAlloc::kInBounds);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address,
                                              address + requested_size / 2, 0u),
                PtrPosWithinAlloc::kInBounds);
#if PA_BUILDFLAG(BACKUP_REF_PTR_POISON_OOB_PTR)
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address,
                                              address + requested_size - 1, 1u),
                PtrPosWithinAlloc::kInBounds);
      EXPECT_EQ(
          IsPtrWithinSameAllocInBRPPool(address, address + requested_size, 1u),
          PtrPosWithinAlloc::kAllocEnd);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address,
                                              address + requested_size - 4, 4u),
                PtrPosWithinAlloc::kInBounds);
      for (size_t subtrahend = 0; subtrahend < 4; subtrahend++) {
        EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                      address, address + requested_size - subtrahend, 4u),
                  PtrPosWithinAlloc::kAllocEnd);
      }
#else  // PA_BUILDFLAG(BACKUP_REF_PTR_POISON_OOB_PTR)
      EXPECT_EQ(
          IsPtrWithinSameAllocInBRPPool(address, address + requested_size, 0u),
          PtrPosWithinAlloc::kInBounds);
#endif
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address,
                                              address + requested_size + 1, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                    address, address + requested_size + kSuperPageSize, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                    address, address + requested_size + kFarFarAwayDelta, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                    address + requested_size,
                    address + requested_size + kFarFarAwayDelta, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                    address + requested_size,
                    address + requested_size + kSuperPageSize, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size,
                                              address + requested_size + 1, 0u),
                PtrPosWithinAlloc::kFarOOB);
#if PA_BUILDFLAG(BACKUP_REF_PTR_POISON_OOB_PTR)
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size - 1,
                                              address + requested_size - 1, 1u),
                PtrPosWithinAlloc::kInBounds);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size - 1,
                                              address + requested_size, 1u),
                PtrPosWithinAlloc::kAllocEnd);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size,
                                              address + requested_size, 1u),
                PtrPosWithinAlloc::kAllocEnd);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size - 4,
                                              address + requested_size - 4, 4u),
                PtrPosWithinAlloc::kInBounds);
      for (size_t addend = 1; addend < 4; addend++) {
        EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                      address + requested_size - 4,
                      address + requested_size - 4 + addend, 4u),
                  PtrPosWithinAlloc::kAllocEnd);
      }
#else  // PA_BUILDFLAG(BACKUP_REF_PTR_POISON_OOB_PTR)
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size,
                                              address + requested_size, 0u),
                PtrPosWithinAlloc::kInBounds);
#endif
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(
                    address + requested_size,
                    address + requested_size - (requested_size / 2), 0u),
                PtrPosWithinAlloc::kInBounds);
      EXPECT_EQ(
          IsPtrWithinSameAllocInBRPPool(address + requested_size, address, 0u),
          PtrPosWithinAlloc::kInBounds);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size,
                                              address - 1, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size,
                                              address - kSuperPageSize, 0u),
                PtrPosWithinAlloc::kFarOOB);
      EXPECT_EQ(IsPtrWithinSameAllocInBRPPool(address + requested_size,
                                              address - kFarFarAwayDelta, 0u),
                PtrPosWithinAlloc::kFarOOB);
    }

    for (void* ptr : ptrs) {
      allocator.root()->Free(ptr);
    }
  }
}

TEST_P(PartitionAllocTest, GetSlotStartMultiplePages) {
  if (!UseBRPPool()) {
    return;
  }

  auto* root = allocator.root();
  // Find the smallest bucket with multiple PartitionPages. When searching for
  // a bucket here, we need to check two conditions:
  // (1) The bucket is used in our current bucket distribution.
  // (2) The bucket is large enough that our requested size (see below) will be
  // non-zero.
  size_t real_size = 0;
  for (const auto& bucket :
       base::span(root->buckets_).first<BucketIndexLookup::kNumBuckets>()) {
    if (root->buckets_[SizeToIndex(bucket.slot_size)].slot_size !=
        bucket.slot_size) {
      continue;
    }
    if (bucket.slot_size <= ExtraAllocSize(allocator)) {
      continue;
    }
    if (bucket.num_system_pages_per_slot_span >
        NumSystemPagesPerPartitionPage()) {
      real_size = bucket.slot_size;
      break;
    }
  }

  // Make sure that we've managed to find an appropriate bucket.
  ASSERT_GT(real_size, 0u);

  const size_t requested_size = real_size - ExtraAllocSize(allocator);
  // Double check we don't end up with 0 or negative size.
  EXPECT_GT(requested_size, 0u);
  EXPECT_LE(requested_size, real_size);
  const auto* bucket = &allocator.root()->buckets_[SizeToIndex(real_size)];
  EXPECT_EQ(bucket->slot_size, real_size);
  // Make sure the test is testing multiple partition pages case.
  EXPECT_GT(bucket->num_system_pages_per_slot_span,
            PartitionPageSize() / SystemPageSize());
  size_t num_slots =
      (bucket->num_system_pages_per_slot_span * SystemPageSize()) / real_size;
  std::vector<void*> ptrs;
  for (size_t i = 0; i < num_slots; ++i) {
    ptrs.push_back(allocator.root()->Alloc(requested_size, type_name));
  }
  for (void* ptr : ptrs) {
    UntaggedAddr address = tagging::StripTag(ptr);
    SlotStart slot_start = SlotStart::Unchecked(ptr);
    EXPECT_EQ(allocator.root()->AllocationCapacityFromSlotStart(
                  slot_start.StripTag()),
              requested_size);
    for (size_t offset = 0; offset < requested_size; offset += 13) {
      EXPECT_EQ(SlotAddressAndSize::FromBRPPool(address + offset).slot_start,
                slot_start.StripTag());
    }
    allocator.root()->Free(ptr);
  }
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

// Test the realloc() contract.
TEST_P(PartitionAllocTest, Realloc) {
  // realloc(0, size) should be equivalent to malloc().
  void* ptr = allocator.root()->Realloc(nullptr, kTestAllocSize, type_name);
  PA_UNSAFE_TODO(memset(ptr, 'A', kTestAllocSize));
  auto* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr).StripTag(), allocator.root());
  // realloc(ptr, 0) should be equivalent to free().
  void* ptr2 = allocator.root()->Realloc(ptr, 0, type_name);
  EXPECT_EQ(nullptr, ptr2);
  EXPECT_EQ(SlotStart::Unchecked(ptr).StripTag(),
            UntagPtr(slot_span->get_freelist_head()));

  // Test that growing an allocation with realloc() copies everything from the
  // old allocation.
  size_t size = SystemPageSize() - ExtraAllocSize(allocator);
  // Confirm size fills the entire slot.
  ASSERT_EQ(size, allocator.root()->AllocationCapacityFromRequestedSize(size));
  // `size + 1` should bump the allocation up into the next slot size.
  ASSERT_NE(SizeToIndex(size + ExtraAllocSize(allocator)),
            SizeToIndex(size + ExtraAllocSize(allocator) + 1));

  ptr = allocator.root()->Alloc(size, type_name);
  PA_UNSAFE_TODO(memset(ptr, 'A', size));
  ptr2 = allocator.root()->Realloc(ptr, size + 1, type_name);
  PA_EXPECT_PTR_NE(ptr, ptr2);
  char* char_ptr2 = static_cast<char*>(ptr2);
  EXPECT_EQ('A', char_ptr2[0]);
  EXPECT_EQ('A', PA_UNSAFE_TODO(char_ptr2[size - 1]));

#if PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)
  if (allocator.root()->brp_enabled()) [[likely]] {
    slot_span = SlotSpanMetadata::FromObjectInnerPtr(ptr2, allocator.root());

    // At the new slot size forced by `size + 1`, there is ample
    // headroom to smuggle the size.
    EXPECT_TRUE(allocator.root()
                    ->InSlotMetadataPointerFromObjectForTesting(ptr2)
                    ->IsSmuggledSizeAvailable());
    EXPECT_EQ(internal::GetSmuggledSize(
                  UntaggedSlotStart::Unchecked(UntagPtr(ptr2)),
                  allocator.root()->GetSlotUsableSize(slot_span)),
              size + 1);
  }
#endif  // PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)

#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  EXPECT_EQ(kUninitializedByte,
            static_cast<unsigned char>(PA_UNSAFE_TODO(char_ptr2[size])));
#endif

  // Test that shrinking an allocation with realloc() also copies everything
  // from the old allocation. Use |size - 1| to test what happens to the extra
  // space before the cookie.
  ptr = allocator.root()->Realloc(ptr2, size - 1, type_name);
  PA_EXPECT_PTR_NE(ptr2, ptr);
  char* char_ptr = static_cast<char*>(ptr);
  EXPECT_EQ('A', char_ptr[0]);
  EXPECT_EQ('A', PA_UNSAFE_TODO(char_ptr[size - 2]));
#if PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)
  if (allocator.root()->brp_enabled()) [[likely]] {
    // `size` has 0 headroom (fills the slot) and can't smuggle the
    // size. `size - 1` has 1 byte of headroom and also can't smuggle
    // the size.
    EXPECT_FALSE(allocator.root()
                     ->InSlotMetadataPointerFromObjectForTesting(ptr)
                     ->IsSmuggledSizeAvailable());
  }
#endif  // PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)

#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  unsigned char expected_byte = kUninitializedByte;
#if PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)
  // Gory implementation detail: the size was smuggled regardless,
  // replacing the last few bytes of the newly allocated slot with the
  // bytes that spell out the value of `size - 1`. The `memcpy()` that
  // moves the object into place then fills the slot with 1 byte to
  // spare. Therefore, we will see the last byte of `size - 1`
  // immediately before the cookie, and not `kUninitializedByte`.
  if (allocator.root()->brp_enabled()) [[likely]] {
    // truncate deliberately.
    expected_byte = internal::base::byte_span_from_ref(size - 1).last<1>()[0];
  }
#endif  // PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)

  EXPECT_EQ(expected_byte,
            static_cast<unsigned char>(PA_UNSAFE_TODO(char_ptr[size - 1])));
#endif

  allocator.root()->Free(ptr);

  // Single-slot slot spans...
  // Test that growing an allocation with realloc() copies everything from the
  // old allocation.
  size = MaxRegularSlotSpanSize() + 1;
  ASSERT_LE(2 * size,
            BucketIndexLookup::kMaxBucketSize);  // should be in single-slot
                                                 // span range
  // Confirm size doesn't fill the entire slot.
  ASSERT_LT(size, allocator.root()->AllocationCapacityFromRequestedSize(size));
  ptr = allocator.root()->Alloc(size, type_name);
  PA_UNSAFE_TODO(memset(ptr, 'A', size));
  ptr2 = allocator.root()->Realloc(ptr, size * 2, type_name);
  PA_EXPECT_PTR_NE(ptr, ptr2);
  char_ptr2 = static_cast<char*>(ptr2);
  EXPECT_EQ('A', char_ptr2[0]);
  EXPECT_EQ('A', PA_UNSAFE_TODO(char_ptr2[size - 1]));
#if PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)
  if (allocator.root()->brp_enabled()) [[likely]] {
    // Single-slot spans do not smuggle sizes.
    EXPECT_FALSE(allocator.root()
                     ->InSlotMetadataPointerFromObjectForTesting(ptr2)
                     ->IsSmuggledSizeAvailable());
  }
#endif  // Not exclusive against the check below.
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  EXPECT_EQ(kUninitializedByte,
            static_cast<unsigned char>(PA_UNSAFE_TODO(char_ptr2[size])));
#endif
  allocator.root()->Free(ptr2);

  // Test that shrinking an allocation with realloc() also copies everything
  // from the old allocation.
  size = 2 * (MaxRegularSlotSpanSize() + 1);
  ASSERT_GT(size / 2, MaxRegularSlotSpanSize());  // in single-slot span range
  ptr = allocator.root()->Alloc(size, type_name);
  PA_UNSAFE_TODO(memset(ptr, 'A', size));
  ptr2 = allocator.root()->Realloc(ptr2, size / 2, type_name);
  PA_EXPECT_PTR_NE(ptr, ptr2);
  char_ptr2 = static_cast<char*>(ptr2);
  EXPECT_EQ('A', char_ptr2[0]);
  EXPECT_EQ('A', PA_UNSAFE_TODO(char_ptr2[size / 2 - 1]));
#if PA_BUILDFLAG(USE_PARTITION_COOKIE)
  // For single-slot slot spans, the cookie is always placed immediately after
  // the allocation.
  EXPECT_EQ(kCookieValue[0],
            static_cast<unsigned char>(PA_UNSAFE_TODO(char_ptr2[size / 2])));
#endif
  allocator.root()->Free(ptr2);

  // Test that shrinking a direct mapped allocation happens in-place.
  // Pick a large size so that Realloc doesn't think it's worthwhile to
  // downsize even if one less super page is used (due to high granularity on
  // 64-bit systems).
  size = 10 * kSuperPageSize + SystemPageSize() - 42;
  ASSERT_GT(size - 32 * SystemPageSize(), BucketIndexLookup::kMaxBucketSize);
  ptr = allocator.root()->Alloc(size, type_name);
  SlotStart slot_start = SlotStart::Unchecked(ptr);
  size_t actual_capacity =
      allocator.root()->AllocationCapacityFromSlotStart(slot_start.StripTag());
  ptr2 = allocator.root()->Realloc(ptr, size - SystemPageSize(), type_name);
  SlotStart slot_start2 = SlotStart::Unchecked(ptr2);
  EXPECT_EQ(slot_start.StripTag(), slot_start2.StripTag());
  EXPECT_EQ(actual_capacity - SystemPageSize(),
            allocator.root()->AllocationCapacityFromSlotStart(
                slot_start2.StripTag()));
  void* ptr3 =
      allocator.root()->Realloc(ptr2, size - 32 * SystemPageSize(), type_name);
  SlotStart slot_start3 = SlotStart::Unchecked(ptr3);
  EXPECT_EQ(slot_start2.StripTag(), slot_start3.StripTag());
  EXPECT_EQ(actual_capacity - 32 * SystemPageSize(),
            allocator.root()->AllocationCapacityFromSlotStart(
                slot_start3.StripTag()));
  // Test that a previously in-place shrunk direct mapped allocation can be
  // expanded up again up to its original size.
  ptr = allocator.root()->Realloc(ptr3, size, type_name);
  slot_start = SlotStart::Unchecked(ptr);
  EXPECT_EQ(slot_start3.StripTag(), slot_start.StripTag());
  EXPECT_EQ(actual_capacity, allocator.root()->AllocationCapacityFromSlotStart(
                                 slot_start.StripTag()));
  // Test that the allocation can be expanded in place up to its capacity.
  ptr2 = allocator.root()->Realloc(ptr, actual_capacity, type_name);
  slot_start2 = SlotStart::Unchecked(ptr2);
  EXPECT_EQ(slot_start.StripTag(), slot_start2.StripTag());
  EXPECT_EQ(actual_capacity, allocator.root()->AllocationCapacityFromSlotStart(
                                 slot_start2.StripTag()));
  // Test that a direct mapped allocation is performed not in-place when the
  // new size is small enough.
  ptr3 = allocator.root()->Realloc(ptr2, SystemPageSize(), type_name);
  slot_start3 = SlotStart::Unchecked(ptr3);
  EXPECT_NE(slot_start.StripTag(), slot_start3.StripTag());

  allocator.root()->Free(ptr3);
}

TEST_P(PartitionAllocTest, ReallocDirectMapAligned) {
  size_t alignments[] = {
      PartitionPageSize(),
      2 * PartitionPageSize(),
      kMaxSupportedAlignment / 2,
      kMaxSupportedAlignment,
  };

  for (size_t alignment : alignments) {
    // Test that shrinking a direct mapped allocation happens in-place.
    // Pick a large size so that Realloc doesn't think it's worthwhile to
    // downsize even if one less super page is used (due to high granularity on
    // 64-bit systems), even if the alignment padding is taken out.
    size_t size = 10 * kSuperPageSize + SystemPageSize() - 42;
    ASSERT_GT(size, BucketIndexLookup::kMaxBucketSize);
    void* ptr =
        allocator.root()->AllocInternalForTesting(size, alignment, type_name);
    SlotStart slot_start = SlotStart::Unchecked(ptr);
    size_t actual_capacity = allocator.root()->AllocationCapacityFromSlotStart(
        slot_start.StripTag());
    void* ptr2 =
        allocator.root()->Realloc(ptr, size - SystemPageSize(), type_name);
    SlotStart slot_start2 = SlotStart::Unchecked(ptr2);
    EXPECT_EQ(slot_start.StripTag(), slot_start2.StripTag());
    EXPECT_EQ(actual_capacity - SystemPageSize(),
              allocator.root()->AllocationCapacityFromSlotStart(
                  slot_start2.StripTag()));
    void* ptr3 = allocator.root()->Realloc(ptr2, size - 32 * SystemPageSize(),
                                           type_name);
    SlotStart slot_start3 = SlotStart::Unchecked(ptr3);
    EXPECT_EQ(slot_start2.StripTag(), slot_start3.StripTag());
    EXPECT_EQ(actual_capacity - 32 * SystemPageSize(),
              allocator.root()->AllocationCapacityFromSlotStart(
                  slot_start3.StripTag()));

    // Test that a previously in-place shrunk direct mapped allocation can be
    // expanded up again up to its original size.
    ptr = allocator.root()->Realloc(ptr3, size, type_name);
    slot_start = SlotStart::Unchecked(ptr);
    EXPECT_EQ(slot_start3.StripTag(), slot_start.StripTag());
    EXPECT_EQ(actual_capacity,
              allocator.root()->AllocationCapacityFromSlotStart(
                  slot_start.StripTag()));

    // Test that the allocation can be expanded in place up to its capacity.
    ptr2 = allocator.root()->Realloc(ptr, actual_capacity, type_name);
    slot_start2 = SlotStart::Unchecked(ptr2);
    EXPECT_EQ(slot_start.StripTag(), slot_start2.StripTag());
    EXPECT_EQ(actual_capacity,
              allocator.root()->AllocationCapacityFromSlotStart(
                  slot_start2.StripTag()));

    // Test that a direct mapped allocation is performed not in-place when the
    // new size is small enough.
    ptr3 = allocator.root()->Realloc(ptr2, SystemPageSize(), type_name);
    slot_start3 = SlotStart::Unchecked(ptr3);
    EXPECT_NE(slot_start2.StripTag(), slot_start3.StripTag());

    allocator.root()->Free(ptr3);
  }
}

TEST_P(PartitionAllocTest, ReallocDirectMapAlignedRelocate) {
  // Pick size such that the alignment will put it cross the super page
  // boundary.
  size_t size = 2 * kSuperPageSize - kMaxSupportedAlignment + SystemPageSize();
  ASSERT_GT(size, BucketIndexLookup::kMaxBucketSize);
  void* ptr = allocator.root()->AllocInternalForTesting(
      size, kMaxSupportedAlignment, type_name);
  // Reallocating with the same size will actually relocate, because without a
  // need for alignment we can downsize the reservation significantly.
  void* ptr2 = allocator.root()->Realloc(ptr, size, type_name);
  PA_EXPECT_PTR_NE(ptr, ptr2);
  allocator.root()->Free(ptr2);

  // Again pick size such that the alignment will put it cross the super page
  // boundary, but this time make it so large that Realloc doesn't fing it worth
  // shrinking.
  size = 10 * kSuperPageSize - kMaxSupportedAlignment + SystemPageSize();
  ASSERT_GT(size, BucketIndexLookup::kMaxBucketSize);
  ptr = allocator.root()->AllocInternalForTesting(size, kMaxSupportedAlignment,
                                                  type_name);
  ptr2 = allocator.root()->Realloc(ptr, size, type_name);
  EXPECT_EQ(ptr, ptr2);
  allocator.root()->Free(ptr2);
}

// Tests the handing out of freelists for partial slot spans.
TEST_P(PartitionAllocTest, PartialPageFreelists) {
  size_t big_size = SystemPageSize() - ExtraAllocSize(allocator);
  size_t bucket_index = SizeToIndex(big_size + ExtraAllocSize(allocator));
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);

  void* ptr = allocator.root()->Alloc(big_size, type_name);
  EXPECT_TRUE(ptr);

  auto* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr).StripTag(), allocator.root());
  size_t total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      (big_size + ExtraAllocSize(allocator));
  EXPECT_EQ(4u, total_slots);
  // The freelist should have one entry, because we were able to exactly fit
  // one object slot and one freelist pointer (the null that the head points
  // to) into a system page.
  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  EXPECT_EQ(3u, slot_span->num_unprovisioned_slots);

  void* ptr2 = allocator.root()->Alloc(big_size, type_name);
  EXPECT_TRUE(ptr2);
  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_EQ(2u, slot_span->num_allocated_slots);
  EXPECT_EQ(2u, slot_span->num_unprovisioned_slots);

  void* ptr3 = allocator.root()->Alloc(big_size, type_name);
  EXPECT_TRUE(ptr3);
  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_EQ(3u, slot_span->num_allocated_slots);
  EXPECT_EQ(1u, slot_span->num_unprovisioned_slots);

  void* ptr4 = allocator.root()->Alloc(big_size, type_name);
  EXPECT_TRUE(ptr4);
  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_EQ(4u, slot_span->num_allocated_slots);
  EXPECT_EQ(0u, slot_span->num_unprovisioned_slots);

  void* ptr5 = allocator.root()->Alloc(big_size, type_name);
  EXPECT_TRUE(ptr5);

  auto* slot_span2 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr5).StripTag(), allocator.root());
  EXPECT_EQ(1u, slot_span2->num_allocated_slots);

  // Churn things a little whilst there's a partial slot span freelist.
  allocator.root()->Free(ptr);
  ptr = allocator.root()->Alloc(big_size, type_name);
  void* ptr6 = allocator.root()->Alloc(big_size, type_name);

  allocator.root()->Free(ptr);
  allocator.root()->Free(ptr2);
  allocator.root()->Free(ptr3);
  allocator.root()->Free(ptr4);
  allocator.root()->Free(ptr5);
  allocator.root()->Free(ptr6);
  EXPECT_TRUE(slot_span->in_empty_cache());
  EXPECT_TRUE(slot_span2->in_empty_cache());
  EXPECT_TRUE(slot_span2->get_freelist_head());
  EXPECT_EQ(0u, slot_span2->num_allocated_slots);

  // Size that's just above half a page.
  size_t non_dividing_size =
      SystemPageSize() / 2 + 1 - ExtraAllocSize(allocator);
  bucket_index = SizeToIndex(non_dividing_size + ExtraAllocSize(allocator));
  bucket = PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);

  ptr = allocator.root()->Alloc(non_dividing_size, type_name);
  EXPECT_TRUE(ptr);

  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      bucket->slot_size;

  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  EXPECT_EQ(total_slots - 1, slot_span->num_unprovisioned_slots);

  ptr2 = allocator.root()->Alloc(non_dividing_size, type_name);
  EXPECT_TRUE(ptr2);
  EXPECT_TRUE(slot_span->get_freelist_head());
  EXPECT_EQ(2u, slot_span->num_allocated_slots);
  // 2 slots got provisioned: the first one fills the rest of the first (already
  // provision page) and exceeds it by just a tad, thus leading to provisioning
  // a new page, and the second one fully fits within that new page.
  EXPECT_EQ(total_slots - 3, slot_span->num_unprovisioned_slots);

  ptr3 = allocator.root()->Alloc(non_dividing_size, type_name);
  EXPECT_TRUE(ptr3);
  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_EQ(3u, slot_span->num_allocated_slots);
  EXPECT_EQ(total_slots - 3, slot_span->num_unprovisioned_slots);

  allocator.root()->Free(ptr);
  allocator.root()->Free(ptr2);
  allocator.root()->Free(ptr3);
  EXPECT_TRUE(slot_span->in_empty_cache());
  EXPECT_TRUE(slot_span2->get_freelist_head());
  EXPECT_EQ(0u, slot_span2->num_allocated_slots);

  // And test a couple of sizes that do not cross SystemPageSize() with a
  // single allocation.
  size_t medium_size = (SystemPageSize() / 2) - ExtraAllocSize(allocator);
  bucket_index = SizeToIndex(medium_size + ExtraAllocSize(allocator));
  bucket = PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);

  ptr = allocator.root()->Alloc(medium_size, type_name);
  EXPECT_TRUE(ptr);
  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      (medium_size + ExtraAllocSize(allocator));
  size_t first_slot_span_slots =
      SystemPageSize() / (medium_size + ExtraAllocSize(allocator));
  EXPECT_EQ(2u, first_slot_span_slots);
  EXPECT_EQ(total_slots - first_slot_span_slots,
            slot_span->num_unprovisioned_slots);

  allocator.root()->Free(ptr);

  size_t small_size = (SystemPageSize() / 4) - ExtraAllocSize(allocator);
  bucket_index = SizeToIndex(small_size + ExtraAllocSize(allocator));
  bucket = PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);

  ptr = allocator.root()->Alloc(small_size, type_name);
  EXPECT_TRUE(ptr);
  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      (small_size + ExtraAllocSize(allocator));
  first_slot_span_slots =
      SystemPageSize() / (small_size + ExtraAllocSize(allocator));
  EXPECT_EQ(total_slots - first_slot_span_slots,
            slot_span->num_unprovisioned_slots);

  allocator.root()->Free(ptr);
  EXPECT_TRUE(slot_span->get_freelist_head());
  EXPECT_EQ(0u, slot_span->num_allocated_slots);

  ASSERT_LT(ExtraAllocSize(allocator), 64u);
  size_t very_small_size = (ExtraAllocSize(allocator) <= 32)
                               ? (32 - ExtraAllocSize(allocator))
                               : (64 - ExtraAllocSize(allocator));
  size_t very_small_adjusted_size =
      allocator.root()->AdjustSize0IfNeeded(very_small_size);
  bucket_index =
      SizeToIndex(very_small_adjusted_size + ExtraAllocSize(allocator));
  bucket = PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);

  ptr = allocator.root()->Alloc(very_small_size, type_name);
  EXPECT_TRUE(ptr);
  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  size_t very_small_actual_size = PartitionRoot::GetExternalUsableSize(ptr);
  total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      (very_small_actual_size + ExtraAllocSize(allocator));
  first_slot_span_slots =
      SystemPageSize() / (very_small_actual_size + ExtraAllocSize(allocator));
  EXPECT_EQ(total_slots - first_slot_span_slots,
            slot_span->num_unprovisioned_slots);

  allocator.root()->Free(ptr);
  EXPECT_TRUE(slot_span->get_freelist_head());
  EXPECT_EQ(0u, slot_span->num_allocated_slots);

  // And try an allocation size (against the generic allocator) that is
  // larger than a system page.
  size_t page_and_a_half_size =
      (SystemPageSize() + (SystemPageSize() / 2)) - ExtraAllocSize(allocator);
  ptr = allocator.root()->Alloc(page_and_a_half_size, type_name);
  EXPECT_TRUE(ptr);
  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  // Only the first slot was provisioned, and that's the one that was just
  // allocated so the free list is empty.
  EXPECT_TRUE(!slot_span->get_freelist_head());
  total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      (page_and_a_half_size + ExtraAllocSize(allocator));
  EXPECT_EQ(total_slots - 1, slot_span->num_unprovisioned_slots);
  ptr2 = allocator.root()->Alloc(page_and_a_half_size, type_name);
  EXPECT_TRUE(ptr);
  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  EXPECT_EQ(2u, slot_span->num_allocated_slots);
  // As above, only one slot was provisioned.
  EXPECT_TRUE(!slot_span->get_freelist_head());
  EXPECT_EQ(total_slots - 2, slot_span->num_unprovisioned_slots);
  allocator.root()->Free(ptr);
  allocator.root()->Free(ptr2);

  // And then make sure than exactly the page size only faults one page.
  size_t page_size = SystemPageSize() - ExtraAllocSize(allocator);
  ptr = allocator.root()->Alloc(page_size, type_name);
  EXPECT_TRUE(ptr);
  slot_span = SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(),
                                      allocator.root());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  EXPECT_TRUE(slot_span->get_freelist_head());
  total_slots =
      (slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize()) /
      (page_size + ExtraAllocSize(allocator));
  EXPECT_EQ(total_slots - 2, slot_span->num_unprovisioned_slots);
  allocator.root()->Free(ptr);
}

// Checks that with a min provisioning size, enough slots are provisioned at
// once to cover it, and that the slot span can still be fully used.
TEST_P(PartitionAllocTest, MinProvisioningSize) {
  constexpr size_t kMinProvisioningSize = 64 * 1024;
  PartitionRoot::SetMinProvisioningSize(kMinProvisioningSize);
  struct ResetMinProvisioningSize {
    ~ResetMinProvisioningSize() { PartitionRoot::SetMinProvisioningSize(0); }
  } reset_min_provisioning_size;

  for (size_t raw_size :
       {size_t{16}, size_t{100}, size_t{1000}, SystemPageSize() / 2 + 1,
        SystemPageSize() + 16, size_t{9000}}) {
    const size_t size = raw_size > ExtraAllocSize(allocator)
                            ? raw_size - ExtraAllocSize(allocator)
                            : 1;
    void* ptr = allocator.root()->Alloc(size, type_name);
    ASSERT_TRUE(ptr);
    auto* slot_span = SlotSpan::FromSlotStart(
        SlotStart::Unchecked(ptr).StripTag(), allocator.root());
    const size_t slot_size = slot_span->bucket->slot_size;
    const size_t span_size =
        slot_span->bucket->num_system_pages_per_slot_span * SystemPageSize();
    const size_t total_slots = span_size / slot_size;
    // Whole slots covering `kMinProvisioningSize`, rounded up to a system page
    // (any other slot that fits in the committed pages is provisioned too).
    const size_t expected_provisioned_bytes = std::min(
        span_size,
        base::bits::AlignUp(
            std::max<size_t>(kMinProvisioningSize / slot_size, 1) * slot_size,
            SystemPageSize()));
    const size_t expected_provisioned_slots =
        std::min(total_slots, expected_provisioned_bytes / slot_size);
    EXPECT_EQ(1u, slot_span->num_allocated_slots);
    EXPECT_EQ(total_slots - expected_provisioned_slots,
              slot_span->num_unprovisioned_slots)
        << "slot_size=" << slot_size;

    // Use the whole slot span (and then some), touching all the memory.
    std::vector<void*> ptrs = {ptr};
    for (size_t i = 0; i < total_slots + 1; ++i) {
      void* p = allocator.root()->Alloc(size, type_name);
      ASSERT_TRUE(p);
      std::fill_n(static_cast<uint8_t*>(p), size, 0x42);
      ptrs.push_back(p);
    }
    EXPECT_EQ(0u, slot_span->num_unprovisioned_slots);
    for (void* p : ptrs) {
      allocator.root()->Free(p);
    }
  }
}

// Test some of the fragmentation-resistant properties of the allocator.
TEST_P(PartitionAllocTest, SlotSpanRefilling) {
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[test_bucket_index_]);

  // Grab two full slot spans and a non-full slot span.
  auto* slot_span1 = GetFullSlotSpan(kTestAllocSize);
  auto* slot_span2 = GetFullSlotSpan(kTestAllocSize);
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  EXPECT_NE(slot_span1, bucket->active_slot_spans_head);
  EXPECT_NE(slot_span2, bucket->active_slot_spans_head);
  auto* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr).StripTag(), allocator.root());
  EXPECT_EQ(1u, slot_span->num_allocated_slots);

  // Work out a pointer into slot_span2 and free it; and then slot_span1 and
  // free it.
  void* ptr2 = SlotSpan::ToSlotSpanStart(slot_span1, allocator.root())
                   .AsSlotStart()
                   .LoadTagFromMemory()
                   .ToObject();
  allocator.root()->Free(ptr2);
  ptr2 = SlotSpan::ToSlotSpanStart(slot_span2, allocator.root())
             .AsSlotStart()
             .LoadTagFromMemory()
             .ToObject();
  allocator.root()->Free(ptr2);

  // If we perform two allocations from the same bucket now, we expect to
  // refill both the nearly full slot spans.
  std::ignore = allocator.root()->Alloc(kTestAllocSize, type_name);
  std::ignore = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_EQ(1u, slot_span->num_allocated_slots);

  FreeFullSlotSpan(allocator.root(), slot_span2);
  FreeFullSlotSpan(allocator.root(), slot_span1);
  allocator.root()->Free(ptr);
}

// Basic tests to ensure that allocations work for partial page buckets_.
TEST_P(PartitionAllocTest, PartialPages) {
  // Find a size that is backed by a partial partition page.
  size_t size = sizeof(void*);
  size_t bucket_index;

  PartitionRoot::Bucket* bucket = nullptr;
  constexpr size_t kMaxSize = 4000u;
  while (size < kMaxSize) {
    bucket_index = SizeToIndex(size + ExtraAllocSize(allocator));
    bucket = &allocator.root()->buckets_[bucket_index];
    if (bucket->num_system_pages_per_slot_span %
        NumSystemPagesPerPartitionPage()) {
      break;
    }
    size += sizeof(void*);
  }
  EXPECT_LT(size, kMaxSize);

  auto* slot_span1 = GetFullSlotSpan(size);
  auto* slot_span2 = GetFullSlotSpan(size);
  FreeFullSlotSpan(allocator.root(), slot_span2);
  FreeFullSlotSpan(allocator.root(), slot_span1);
}

// Test correct handling if our mapping collides with another.
TEST_P(PartitionAllocTest, MappingCollision) {
  size_t num_pages_per_slot_span = GetNumPagesPerSlotSpan(kTestAllocSize);
  // The -2 is because the first and last partition pages in a super page are
  // guard pages. We also discount the partition pages used for the tag bitmap.
  size_t num_slot_span_needed =
      (NumPartitionPagesPerSuperPage() - 2) / num_pages_per_slot_span;
  size_t num_partition_pages_needed =
      num_slot_span_needed * num_pages_per_slot_span;

  auto first_super_page_pages =
      std::make_unique<const SlotSpan*[]>(num_partition_pages_needed);
  auto second_super_page_pages =
      std::make_unique<const SlotSpan*[]>(num_partition_pages_needed);

  size_t i;
  for (i = 0; i < num_partition_pages_needed; ++i) {
    PA_UNSAFE_TODO(first_super_page_pages[i]) = GetFullSlotSpan(kTestAllocSize);
  }

  uintptr_t slot_span_start =
      SlotSpan::ToSlotSpanStart(first_super_page_pages[0], allocator.root())
          .value();
  EXPECT_EQ(PartitionPageSize(), slot_span_start & kSuperPageOffsetMask);
  uintptr_t super_page = slot_span_start - PartitionPageSize();
  // Map a single system page either side of the mapping for our allocations,
  // with the goal of tripping up alignment of the next mapping.
  uintptr_t map1 =
      AllocPages(super_page - PageAllocationGranularity(),
                 PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kInaccessible),
                 PageTag::kPartitionAlloc);
  EXPECT_TRUE(map1);
  uintptr_t map2 =
      AllocPages(super_page + kSuperPageSize, PageAllocationGranularity(),
                 PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kInaccessible),
                 PageTag::kPartitionAlloc);
  EXPECT_TRUE(map2);

  for (i = 0; i < num_partition_pages_needed; ++i) {
    PA_UNSAFE_TODO(second_super_page_pages[i]) =
        GetFullSlotSpan(kTestAllocSize);
  }

  FreePages(map1, PageAllocationGranularity());
  FreePages(map2, PageAllocationGranularity());

  super_page =
      SlotSpan::ToSlotSpanStart(second_super_page_pages[0], allocator.root())
          .value();
  EXPECT_EQ(PartitionPageSize(), super_page & kSuperPageOffsetMask);
  super_page -= PartitionPageSize();
  // Map a single system page either side of the mapping for our allocations,
  // with the goal of tripping up alignment of the next mapping.
  map1 = AllocPages(super_page - PageAllocationGranularity(),
                    PageAllocationGranularity(), PageAllocationGranularity(),
                    PageAccessibilityConfiguration(
                        PageAccessibilityConfiguration::kReadWriteTagged),
                    PageTag::kPartitionAlloc);
  EXPECT_TRUE(map1);
  map2 = AllocPages(super_page + kSuperPageSize, PageAllocationGranularity(),
                    PageAllocationGranularity(),
                    PageAccessibilityConfiguration(
                        PageAccessibilityConfiguration::kReadWriteTagged),
                    PageTag::kPartitionAlloc);
  EXPECT_TRUE(map2);
  EXPECT_TRUE(TrySetSystemPagesAccess(
      map1, PageAllocationGranularity(),
      PageAccessibilityConfiguration(
          PageAccessibilityConfiguration::kInaccessible)));
  EXPECT_TRUE(TrySetSystemPagesAccess(
      map2, PageAllocationGranularity(),
      PageAccessibilityConfiguration(
          PageAccessibilityConfiguration::kInaccessible)));

  auto* slot_span_in_third_super_page = GetFullSlotSpan(kTestAllocSize);
  FreePages(map1, PageAllocationGranularity());
  FreePages(map2, PageAllocationGranularity());

  EXPECT_EQ(0u, SlotSpan::ToSlotSpanStart(slot_span_in_third_super_page,
                                          allocator.root())
                        .value() &
                    PartitionPageOffsetMask());

  // And make sure we really did get a page in a new superpage.
  EXPECT_NE(
      SlotSpan::ToSlotSpanStart(first_super_page_pages[0], allocator.root())
              .value() &
          kSuperPageBaseMask,
      SlotSpan::ToSlotSpanStart(slot_span_in_third_super_page, allocator.root())
              .value() &
          kSuperPageBaseMask);
  EXPECT_NE(
      SlotSpan::ToSlotSpanStart(second_super_page_pages[0], allocator.root())
              .value() &
          kSuperPageBaseMask,
      SlotSpan::ToSlotSpanStart(slot_span_in_third_super_page, allocator.root())
              .value() &
          kSuperPageBaseMask);

  FreeFullSlotSpan(allocator.root(), slot_span_in_third_super_page);
  for (i = 0; i < num_partition_pages_needed; ++i) {
    FreeFullSlotSpan(allocator.root(),
                     PA_UNSAFE_TODO(first_super_page_pages[i]));
    FreeFullSlotSpan(allocator.root(),
                     PA_UNSAFE_TODO(second_super_page_pages[i]));
  }
}

// Tests that slot spans in the free slot span cache do get freed as
// appropriate.
TEST_P(PartitionAllocTest, FreeCache) {
  EXPECT_EQ(0U, allocator.root()->get_total_size_of_committed_pages());

  size_t big_size = 1000 - ExtraAllocSize(allocator);
  size_t bucket_index = SizeToIndex(big_size + ExtraAllocSize(allocator));
  PartitionBucket* bucket = &allocator.root()->buckets_[bucket_index];

  void* ptr = allocator.root()->Alloc(big_size, type_name);
  EXPECT_TRUE(ptr);
  auto* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr).StripTag(), allocator.root());
  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  // Lazy commit commits only needed pages.
  size_t expected_committed_size =
      kUseLazyCommit ? SystemPageSize() : PartitionPageSize();
  EXPECT_EQ(expected_committed_size,
            allocator.root()->get_total_size_of_committed_pages());
  allocator.root()->Free(ptr);
  EXPECT_EQ(0u, slot_span->num_allocated_slots);
  EXPECT_TRUE(slot_span->in_empty_cache());
  EXPECT_TRUE(slot_span->get_freelist_head());

  ClearEmptySlotSpanCache();

  // Flushing the cache should have really freed the unused slot spans.
  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_FALSE(slot_span->in_empty_cache());
  EXPECT_EQ(0u, slot_span->num_allocated_slots);
  EXPECT_EQ(0u, allocator.root()->get_total_size_of_committed_pages());

  // Check that an allocation works ok whilst in this state (a free'd slot span
  // as the active slot spans head).
  ptr = allocator.root()->Alloc(big_size, type_name);
  EXPECT_FALSE(bucket->empty_slot_spans_head);
  allocator.root()->Free(ptr);

  // Also check that a slot span that is bouncing immediately between empty and
  // used does not get freed.
  for (size_t i = 0; i < kMaxEmptySlotSpanRingSize * 2; ++i) {
    ptr = allocator.root()->Alloc(big_size, type_name);
    EXPECT_TRUE(slot_span->get_freelist_head());
    allocator.root()->Free(ptr);
    EXPECT_TRUE(slot_span->get_freelist_head());
  }
  EXPECT_EQ(expected_committed_size,
            allocator.root()->get_total_size_of_committed_pages());
}

// Tests for a bug we had with losing references to free slot spans.
TEST_P(PartitionAllocTest, LostFreeSlotSpansBug) {
  size_t size = PartitionPageSize() - ExtraAllocSize(allocator);

  void* ptr = allocator.root()->Alloc(size, type_name);
  EXPECT_TRUE(ptr);
  void* ptr2 = allocator.root()->Alloc(size, type_name);
  EXPECT_TRUE(ptr2);

  const SlotSpan* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr).StripTag(), allocator.root());
  const SlotSpan* slot_span2 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr2).StripTag(), allocator.root());
  PartitionBucket* bucket = slot_span->bucket;

  EXPECT_EQ(nullptr, bucket->empty_slot_spans_head);
  EXPECT_EQ(1u, slot_span->num_allocated_slots);
  EXPECT_EQ(1u, slot_span2->num_allocated_slots);
  EXPECT_TRUE(slot_span->is_full());
  EXPECT_TRUE(slot_span2->is_full());
  // The first span was kicked out from the active list, but the second one
  // wasn't.
  EXPECT_TRUE(slot_span->marked_full);
  EXPECT_FALSE(slot_span2->marked_full);

  allocator.root()->Free(ptr);
  allocator.root()->Free(ptr2);

  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_TRUE(bucket->empty_slot_spans_head->next_slot_span);
  EXPECT_EQ(0u, slot_span->num_allocated_slots);
  EXPECT_EQ(0u, slot_span2->num_allocated_slots);
  EXPECT_FALSE(slot_span->is_full());
  EXPECT_FALSE(slot_span->is_full());
  EXPECT_FALSE(slot_span->marked_full);
  EXPECT_FALSE(slot_span2->marked_full);
  EXPECT_TRUE(slot_span->get_freelist_head());
  EXPECT_TRUE(slot_span2->get_freelist_head());

  ClearEmptySlotSpanCache();

  EXPECT_FALSE(slot_span->get_freelist_head());
  EXPECT_FALSE(slot_span2->get_freelist_head());

  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_TRUE(bucket->empty_slot_spans_head->next_slot_span);
  EXPECT_EQ(SlotSpan::get_sentinel_slot_span(), bucket->active_slot_spans_head);

  // At this moment, we have two decommitted slot spans, on the empty list.
  ptr = allocator.root()->Alloc(size, type_name);
  EXPECT_TRUE(ptr);
  allocator.root()->Free(ptr);

  EXPECT_EQ(SlotSpan::get_sentinel_slot_span(), bucket->active_slot_spans_head);
  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_TRUE(bucket->decommitted_slot_spans_head);

  ClearEmptySlotSpanCache();

  // We're now set up to trigger a historical bug by scanning over the active
  // slot spans list. The current code gets into a different state, but we'll
  // keep the test as being an interesting corner case.
  ptr = allocator.root()->Alloc(size, type_name);
  EXPECT_TRUE(ptr);
  allocator.root()->Free(ptr);

  EXPECT_TRUE(bucket->is_valid());
  EXPECT_TRUE(bucket->empty_slot_spans_head);
  EXPECT_TRUE(bucket->decommitted_slot_spans_head);
}

#if PA_USE_DEATH_TESTS()

// Unit tests that check if an allocation fails in "return null" mode,
// repeating it doesn't crash, and still returns null. The tests need to
// stress memory subsystem limits to do so, hence they try to allocate
// 6 GB of memory, each with a different per-allocation block sizes.
//
// On 64-bit systems we need to restrict the address space to force allocation
// failure, so these tests run only on POSIX systems that provide setrlimit(),
// and use it to limit address space to 6GB.
//
// Disable these tests on Android because, due to the allocation-heavy behavior,
// they tend to get OOM-killed rather than pass.
//
// Disable these test on Windows, since they run slower, so tend to timeout and
// cause flake.
#if !PA_BUILDFLAG(IS_WIN) &&                                         \
        (!PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) ||                       \
         (PA_BUILDFLAG(IS_POSIX) &&                                  \
          !(PA_BUILDFLAG(IS_APPLE) || PA_BUILDFLAG(IS_ANDROID)))) || \
    PA_BUILDFLAG(IS_FUCHSIA)
#define MAYBE_RepeatedAllocReturnNullDirect RepeatedAllocReturnNullDirect
#define MAYBE_RepeatedReallocReturnNullDirect RepeatedReallocReturnNullDirect
#else
#define MAYBE_RepeatedAllocReturnNullDirect \
  DISABLED_RepeatedAllocReturnNullDirect
#define MAYBE_RepeatedReallocReturnNullDirect \
  DISABLED_RepeatedReallocReturnNullDirect
#endif

// The following four tests wrap a called function in an expect death statement
// to perform their test, because they are non-hermetic. Specifically they are
// going to attempt to exhaust the allocatable memory, which leaves the
// allocator in a bad global state.
// Performing them as death tests causes them to be forked into their own
// process, so they won't pollute other tests.
//
// These tests are *very* slow when PA_BUILDFLAG(DCHECKS_ARE_ON), because they
// memset() many GiB of data (see crbug.com/1168168).
// TODO(lizeb): make these tests faster.
TEST_P(PartitionAllocDeathTest, MAYBE_RepeatedAllocReturnNullDirect) {
#if defined(UNDEFINED_SANITIZER)
  // TODO(crbug.com/581064697): Re-enable once PartitionDirectMap() honors
  // AllocFlags::kReturnNull when committing metadata/BRP pages.
  if (GetBucketDistribution() == BucketDistribution::kNeutral &&
      !UseThreadIsolatedPool()) {
    GTEST_SKIP() << "crbug.com/581064697";
  }
#endif
  // A direct-mapped allocation size.
  size_t direct_map_size = 32 * 1024 * 1024;
  ASSERT_GT(direct_map_size, BucketIndexLookup::kMaxBucketSize);
  EXPECT_DEATH(DoReturnNullTest(direct_map_size, kPartitionAlloc),
               "Passed DoReturnNullTest");
}

// Repeating above test with Realloc
TEST_P(PartitionAllocDeathTest, MAYBE_RepeatedReallocReturnNullDirect) {
  size_t direct_map_size = 32 * 1024 * 1024;
  ASSERT_GT(direct_map_size, BucketIndexLookup::kMaxBucketSize);
  EXPECT_DEATH(DoReturnNullTest(direct_map_size, kPartitionRealloc),
               "Passed DoReturnNullTest");
}

// TODO(crbug.com/40855174) re-enable the tests below, once the allocator
// actually returns nullptr for non direct-mapped allocations.
// When doing so, they will need to be made MAYBE_ like those above.
//
// Tests "return null" with a 512 kB block size.
TEST_P(PartitionAllocDeathTest, DISABLED_RepeatedAllocReturnNull) {
  // A single-slot but non-direct-mapped allocation size.
  size_t single_slot_size = 512 * 1024;
  ASSERT_GT(single_slot_size, MaxRegularSlotSpanSize());
  ASSERT_LE(single_slot_size, BucketIndexLookup::kMaxBucketSize);
  EXPECT_DEATH(DoReturnNullTest(single_slot_size, kPartitionAlloc),
               "Passed DoReturnNullTest");
}

// Repeating above test with Realloc.
TEST_P(PartitionAllocDeathTest, DISABLED_RepeatedReallocReturnNull) {
  size_t single_slot_size = 512 * 1024;
  ASSERT_GT(single_slot_size, MaxRegularSlotSpanSize());
  ASSERT_LE(single_slot_size, BucketIndexLookup::kMaxBucketSize);
  EXPECT_DEATH(DoReturnNullTest(single_slot_size, kPartitionRealloc),
               "Passed DoReturnNullTest");
}

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
// Check that Arm's memory tagging extension (MTE) is correctly protecting
// freed pointers. Writes to a free pointer should result in a crash.
TEST_P(PartitionAllocDeathTest, MTEProtectsFreedPtr) {
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    // This test won't pass on systems without MTE.
    GTEST_SKIP();
  }

  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kSynchronous);
  ASSERT_TRUE(GetMemoryTaggingModeForCurrentThread() !=
              TagViolationReportingMode::kDisabled)
      << "Test was built with MTE enabled and the CPU supports it, but MTE is "
         "currently disabled in the device.";

  constexpr uint64_t kCookie = 0x1234567890ABCDEF;
  constexpr uint64_t kQuarantined = 0xEFEFEFEFEFEFEFEF;

  // Make an arbitrary-sized small allocation.
  size_t alloc_size = 64 - ExtraAllocSize(allocator);
  uint64_t* ptr =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  EXPECT_TRUE(ptr);

  // Check that the allocation's writable.
  *ptr = kCookie;

  // Invalidate ptr by freeing it.
  allocator.root()->Free(ptr);

  // Writing to ptr after free() should crash
#if PA_BUILDFLAG(IS_APPLE)
  // XNU terminates the process via a Mach exception rather than SIGSEGV.
  EXPECT_DEATH(*ptr = kQuarantined, "");
#else
  EXPECT_EXIT(
      {
        // Should be in synchronous MTE mode for running this test.
        *ptr = kQuarantined;
      },
      testing::KilledBySignal(SIGSEGV), "");
#endif
}

// Check that accessing freed memory will not trigger a crash in
// SuspendTagCheckingScope.
TEST_P(PartitionAllocDeathTest, SuspendTagCheckingScope) {
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    // This test won't pass on systems without MTE.
    GTEST_SKIP();
  }

  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kSynchronous);
  ASSERT_TRUE(GetMemoryTaggingModeForCurrentThread() !=
              TagViolationReportingMode::kDisabled)
      << "Test was built with MTE enabled and the CPU supports it, but MTE is "
         "currently disabled in the device.";

  constexpr uint64_t kQuarantined = 0xEFEFEFEFEFEFEFEF;

  // Make an arbitrary-sized small allocation.
  size_t alloc_size = 64 - ExtraAllocSize(allocator);
  uint64_t* ptr =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  EXPECT_TRUE(ptr);

  // Invalidate ptr by freeing it.
  allocator.root()->Free(ptr);

  // Writing to ptr after free() should usually crash but not in
  // |SuspendTagCheckingScope|.
  {
    partition_alloc::SuspendTagCheckingScope scope;
    *ptr = kQuarantined;
  }
  // Check that access after the scope will crash.
#if PA_BUILDFLAG(IS_APPLE)
  EXPECT_DEATH(*ptr = kQuarantined, "");
#else
  EXPECT_EXIT(
      {
        // Should be in synchronous MTE mode for running this test.
        *ptr = kQuarantined;
      },
      testing::KilledBySignal(SIGSEGV), "");
#endif
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

// Make sure that malloc(-1) dies.
// In the past, we had an integer overflow that would alias malloc(-1) to
// malloc(0), which is not good.
TEST_P(PartitionAllocDeathTest, LargeAllocs) {
  // Largest alloc.
  EXPECT_DEATH(allocator.root()->Alloc(static_cast<size_t>(-1), type_name), "");
  EXPECT_DEATH(allocator.root()->AlignedAlloc(64, static_cast<size_t>(-1)), "");
  void* ptr = allocator.root()->Alloc(16, type_name);
  EXPECT_DEATH(
      allocator.root()->Realloc(ptr, static_cast<size_t>(-1), type_name), "");
  EXPECT_DEATH(
      allocator.root()->Realloc(nullptr, static_cast<size_t>(-1), type_name),
      "");
  // And the smallest allocation we expect to die.
  // TODO(bartekn): Separate into its own test, as it wouldn't run (same below).
  EXPECT_DEATH(allocator.root()->Alloc(MaxAllocationSize() + 1, type_name), "");
  EXPECT_DEATH(allocator.root()->AlignedAlloc(64, MaxAllocationSize() + 1), "");
  EXPECT_DEATH(
      allocator.root()->Realloc(ptr, MaxAllocationSize() + 1, type_name), "");
  EXPECT_DEATH(
      allocator.root()->Realloc(nullptr, MaxAllocationSize() + 1, type_name),
      "");
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocDeathTest, AllocationCapacityFromRequestedSizeOverflow) {
  const size_t extras_size = ExtraAllocSize(allocator);
  if (extras_size == 0u) {
    GTEST_SKIP() << "Adding zero extras cannot overflow.";
  }

  const size_t min_overflow =
      std::numeric_limits<size_t>::max() - extras_size + 1u;
  PA_EXPECT_CHECK_DEATH(
      std::ignore =
          allocator.root()->AllocationCapacityFromRequestedSize(min_overflow));
  PA_EXPECT_CHECK_DEATH(
      std::ignore = allocator.root()->AllocationCapacityFromRequestedSize(
          std::numeric_limits<size_t>::max()));
}

TEST_P(PartitionAllocDeathTest, AllowGigaAllocations) {
  // Normal space without kAllowGigaAllocations: fails.
  EXPECT_DEATH(allocator.root()->Alloc(MaxAllocationSize() + 1, type_name), "");
  EXPECT_DEATH(allocator.root()->AlignedAlloc(64, MaxAllocationSize() + 1), "");
  // Normal space with kAllowGigaAllocations: fails because normal space does
  // not allow giga allocations.
  EXPECT_DEATH(allocator.root()->Alloc<AllocFlags::kAllowGigaAllocations>(
                   MaxAllocationSize() + 1, type_name),
               "");
  EXPECT_DEATH(
      allocator.root()->AlignedAlloc<AllocFlags::kAllowGigaAllocations>(
          64, MaxAllocationSize() + 1),
      "");

  PartitionOptions opts;
  opts.allow_giga_allocations = PartitionOptions::kAllowed;
  partition_alloc::PartitionAllocatorForTesting giga_allocator(opts);
  SetDistributionForPartitionRoot(giga_allocator.root(),
                                  GetBucketDistribution());

  // Special space without kAllowGigaAllocations: fails the constexpr check!
  EXPECT_DEATH(giga_allocator.root()->Alloc(MaxAllocationSize() + 1, type_name),
               "");
  EXPECT_DEATH(giga_allocator.root()->AlignedAlloc(64, MaxAllocationSize() + 1),
               "");

  // Special space with kAllowGigaAllocations exceeding MaxGigaAllocationSize():
  // fails!
  EXPECT_DEATH(giga_allocator.root()->Alloc<AllocFlags::kAllowGigaAllocations>(
                   MaxGigaAllocationSize() + 1, type_name),
               "");
  EXPECT_DEATH(
      giga_allocator.root()->AlignedAlloc<AllocFlags::kAllowGigaAllocations>(
          64, MaxGigaAllocationSize() + 1),
      "");
}

// These tests don't work deterministically when BRP is enabled on certain
// architectures. On Free(), BRP's ref-count inside in-slot metadata gets
// overwritten by an encoded freelist pointer. On little-endian 64-bit
// architectures, this happens to be always an even number, which will trigger
// BRP's own CHECK (sic!). On other architectures, it's likely to be an odd
// number >1, which will fool BRP into thinking the memory isn't freed and still
// referenced, thus making it quarantine it and return early, before
// PA_CHECK(slot_start != freelist_head) is reached.
#if !PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) || \
    (PA_BUILDFLAG(HAS_64_BIT_POINTERS) &&           \
     PA_BUILDFLAG(PA_ARCH_CPU_LITTLE_ENDIAN))

// Check that our immediate double-free detection works.
TEST_P(PartitionAllocDeathTest, ImmediateDoubleFree) {
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  allocator.root()->Free(ptr);
  EXPECT_DEATH(allocator.root()->Free(ptr), "");
}

// As above, but when this isn't the only slot in the span.
TEST_P(PartitionAllocDeathTest, ImmediateDoubleFree2ndSlot) {
  void* ptr0 = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr0);
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  allocator.root()->Free(ptr);
  EXPECT_DEATH(allocator.root()->Free(ptr), "");
  allocator.root()->Free(ptr0);
}

// Check that our double-free detection based on |num_allocated_slots| not going
// below 0 works.
//
// Unlike in ImmediateDoubleFree test, we can't have a 2ndSlot version, as this
// protection wouldn't work when there is another slot present in the span. It
// will prevent |num_allocated_slots| from going below 0.
TEST_P(PartitionAllocDeathTest, NumAllocatedSlotsDoubleFree) {
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  void* ptr2 = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr2);
  allocator.root()->Free(ptr);
  allocator.root()->Free(ptr2);
  // This is not an immediate double-free so our immediate detection won't
  // fire. However, it does take |num_allocated_slots| to -1, which is illegal
  // and should be trapped.
  EXPECT_DEATH(allocator.root()->Free(ptr), "");
}

#endif  // !PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) || \
        // (PA_BUILDFLAG(HAS_64_BIT_POINTERS) &&
        // PA_BUILDFLAG(PA_ARCH_CPU_LITTLE_ENDIAN))

// Check that guard pages are present where expected.
TEST_P(PartitionAllocDeathTest, DirectMapGuardPages) {
  const size_t kSizes[] = {
      BucketIndexLookup::kMaxBucketSize + ExtraAllocSize(allocator) + 1,
      BucketIndexLookup::kMaxBucketSize + SystemPageSize(),
      BucketIndexLookup::kMaxBucketSize + PartitionPageSize(),
      partition_alloc::internal::base::bits::AlignUp(
          BucketIndexLookup::kMaxBucketSize + kSuperPageSize, kSuperPageSize) -
          PartitionRoot::GetDirectMapMetadataAndGuardPagesSize()};
  for (size_t size : kSizes) {
    ASSERT_GT(size, BucketIndexLookup::kMaxBucketSize);
    size -= ExtraAllocSize(allocator);
    EXPECT_GT(size, BucketIndexLookup::kMaxBucketSize)
        << "allocation not large enough for direct allocation";
    void* ptr = allocator.root()->Alloc(size, type_name);

    EXPECT_TRUE(ptr);
    char* char_ptr = PA_UNSAFE_TODO(static_cast<char*>(ptr) - kPointerOffset);

    EXPECT_DEATH(*(PA_UNSAFE_TODO(char_ptr - 1)) = 'A', "");
    EXPECT_DEATH(*(PA_UNSAFE_TODO(
                     char_ptr + partition_alloc::internal::base::bits::AlignUp(
                                    size, SystemPageSize()))) = 'A',
                 "");

    allocator.root()->Free(ptr);
  }
}

// These tests rely on precise layout. They handle cookie, not in-slot metadata.
#if !PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) && \
    PA_CONFIG(HAS_FREELIST_SHADOW_ENTRY)

TEST_P(PartitionAllocDeathTest, UseAfterFreeDetection) {
  base::CPU cpu;
  void* data = allocator.root()->Alloc(100);
  allocator.root()->Free(data);

  // use after free, not crashing here, but the next allocation should crash,
  // since we corrupted the freelist.
  PA_UNSAFE_TODO(memset(data, 0x42, 100));
  EXPECT_DEATH(allocator.root()->Alloc(100), "");
}

TEST_P(PartitionAllocDeathTest, FreelistCorruption) {
  base::CPU cpu;
  const size_t alloc_size = 2 * sizeof(void*);
  void** fake_freelist_entry =
      static_cast<void**>(allocator.root()->Alloc(alloc_size));
  fake_freelist_entry[0] = nullptr;
  PA_UNSAFE_TODO(fake_freelist_entry[1]) = nullptr;

  void** uaf_data = static_cast<void**>(allocator.root()->Alloc(alloc_size));
  allocator.root()->Free(uaf_data);
  // Try to confuse the allocator. This is still easy to circumvent willingly,
  // "just" need to set uaf_data[1] to ~uaf_data[0].
  void* previous_uaf_data = PA_UNSAFE_TODO(uaf_data[0]);
  PA_UNSAFE_TODO(uaf_data[0]) = fake_freelist_entry;
  EXPECT_DEATH(allocator.root()->Alloc(alloc_size), "");

  // Restore the freelist entry value, otherwise freelist corruption is detected
  // in TearDown(), crashing this process.
  PA_UNSAFE_TODO(uaf_data[0]) = previous_uaf_data;

  allocator.root()->Free(fake_freelist_entry);
}

// With PA_BUILDFLAG(USE_PARTITION_COOKIE), cookie already handles off-by-one
// detection.
#if !PA_BUILDFLAG(USE_PARTITION_COOKIE)
TEST_P(PartitionAllocDeathTest, OffByOneDetection) {
  const size_t alloc_size = 2 * sizeof(void*);
  char* array = static_cast<char*>(allocator.root()->Alloc(alloc_size));
  if (base::CPU::GetInstanceNoAllocation().has_mte()) {
    EXPECT_DEATH(PA_UNSAFE_TODO(array[alloc_size]) = 'A', "");
  } else {
    char previous_value = PA_UNSAFE_TODO(array[alloc_size]);
    // volatile is required to prevent the compiler from getting too clever and
    // eliding the out-of-bounds write. The root cause is that the PA_MALLOC_FN
    // annotation tells the compiler (among other things) that the returned
    // value cannot alias anything.
    *const_cast<volatile char*>(PA_UNSAFE_TODO(&array[alloc_size])) = 'A';
    // Crash at the next allocation. This assumes that we are touching a new,
    // non-randomized slot span, where the next slot to be handed over to the
    // application directly follows the current one.
    EXPECT_DEATH(allocator.root()->Alloc(alloc_size), "");

    // Restore integrity, otherwise the process will crash in TearDown().
    PA_UNSAFE_TODO(array[alloc_size]) = previous_value;
  }
}

TEST_P(PartitionAllocDeathTest, OffByOneDetectionWithRealisticData) {
  const size_t alloc_size = 2 * sizeof(void*);
  void** array = static_cast<void**>(allocator.root()->Alloc(alloc_size));
  char valid;
  if (base::CPU::GetInstanceNoAllocation().has_mte()) {
    EXPECT_DEATH(PA_UNSAFE_TODO(array[2]) = &valid, "");
  } else {
    void* previous_value = PA_UNSAFE_TODO(array[2]);
    // As above, needs volatile to convince the compiler to perform the write.
    *const_cast<void* volatile*>(PA_UNSAFE_TODO(&array[2])) = &valid;
    // Crash at the next allocation. This assumes that we are touching a new,
    // non-randomized slot span, where the next slot to be handed over to the
    // application directly follows the current one.
    EXPECT_DEATH(allocator.root()->Alloc(alloc_size), "");
    PA_UNSAFE_TODO(array[2]) = previous_value;
  }
}
#endif  // !PA_BUILDFLAG(USE_PARTITION_COOKIE)

#endif  // !PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) &&
        // PA_CONFIG(HAS_FREELIST_SHADOW_ENTRY)

#if PA_BUILDFLAG(USE_PARTITION_COOKIE)
// Similar to PartitionAllocDeathTest/OffByOneDetection, but for cookie.
TEST_P(PartitionAllocDeathTest, OffByOneDetectionByCookie) {
  base::CPU cpu;
  const size_t alloc_size = 2 * sizeof(void*);
  char* array = static_cast<char*>(allocator.root()->Alloc(alloc_size));

  auto* slot_span = PartitionRoot::SlotSpanMetadata::FromObjectInnerPtr(
      array, allocator.root());
  size_t usable_size = allocator.root()->GetSlotUsableSize(slot_span);

  char previous_value = PA_UNSAFE_TODO(array[usable_size]);
  // volatile is required to prevent the compiler from getting too clever and
  // eliding the out-of-bounds write. The root cause is that the PA_MALLOC_FN
  // annotation tells the compiler (among other things) that the returned
  // value cannot alias anything.
  *const_cast<volatile char*>(PA_UNSAFE_TODO(&array[usable_size])) = 'A';
  // Crash at `free()`, either by cookie check failure or InSlotMetadata
  // corruption.
  EXPECT_DEATH(allocator.root()->Free(array), "");
  // Restore integrity, otherwise the process will crash in TearDown().
  PA_UNSAFE_TODO(array[usable_size] = previous_value);
  allocator.root()->Free(array);
}

// Similar to PartitionAllocDeathTest/OffByOneDetectionWithRealisticData, but
// for cookie.
TEST_P(PartitionAllocDeathTest, OffByOneDetectionByCookieWithRealisticData) {
  base::CPU cpu;
  const size_t alloc_size = 2 * sizeof(void*);
  void** array = static_cast<void**>(allocator.root()->Alloc(alloc_size));
  char valid;

  auto* slot_span = PartitionRoot::SlotSpanMetadata::FromObjectInnerPtr(
      array, allocator.root());
  size_t usable_size =
      allocator.root()->GetSlotUsableSize(slot_span) / sizeof(void*);

  void* previous_value = PA_UNSAFE_TODO(array[usable_size]);
  // As above, needs volatile to convince the compiler to perform the write.
  *const_cast<void* volatile*>(PA_UNSAFE_TODO(&array[usable_size])) = &valid;
  // Crash at `free()`, either by cookie check failure or InSlotMetadata
  // corruption.
  EXPECT_DEATH(allocator.root()->Free(array), "");
  // Restore integrity, otherwise the process will crash in TearDown().
  PA_UNSAFE_TODO(array[usable_size] = previous_value);
  allocator.root()->Free(array);
}
#endif  // PA_BUILDFLAG(USE_PARTITION_COOKIE)

#endif  // PA_USE_DEATH_TESTS()

// Tests that |PartitionDumpStats| and |PartitionDumpStats| run without
// crashing and return non-zero values when memory is allocated.
TEST_P(PartitionAllocTest, DumpMemoryStats) {
  {
    void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
    MockPartitionStatsDumper mock_stats_dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true,
                                &mock_stats_dumper);
    EXPECT_TRUE(mock_stats_dumper.IsMemoryAllocationRecorded());
    allocator.root()->Free(ptr);
  }

  // This series of tests checks the active -> empty -> decommitted states.
  {
    {
      void* ptr =
          allocator.root()->Alloc(2048 - ExtraAllocSize(allocator), type_name);
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

      const PartitionBucketMemoryStats* stats = dumper.GetBucketStats(2048);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_EQ(2048u, stats->bucket_slot_size);
      EXPECT_EQ(2048u, stats->active_bytes);
      EXPECT_EQ(1u, stats->active_count);
      EXPECT_EQ(SystemPageSize(), stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->discardable_bytes);
      EXPECT_EQ(0u, stats->num_full_slot_spans);
      EXPECT_EQ(1u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);
      allocator.root()->Free(ptr);
    }

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_FALSE(dumper.IsMemoryAllocationRecorded());

      const PartitionBucketMemoryStats* stats = dumper.GetBucketStats(2048);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_EQ(2048u, stats->bucket_slot_size);
      EXPECT_EQ(0u, stats->active_bytes);
      EXPECT_EQ(0u, stats->active_count);
      EXPECT_EQ(SystemPageSize(), stats->resident_bytes);
      EXPECT_EQ(SystemPageSize(), stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->discardable_bytes);
      EXPECT_EQ(0u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(1u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);
    }

    // TODO(crbug.com/40520833): Commenting this out causes this test to fail
    // when run singly (--gtest_filter=PartitionAllocTest.DumpMemoryStats), but
    // not when run with the others (--gtest_filter=PartitionAllocTest.*).
    ClearEmptySlotSpanCache();

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_FALSE(dumper.IsMemoryAllocationRecorded());

      const PartitionBucketMemoryStats* stats = dumper.GetBucketStats(2048);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_EQ(2048u, stats->bucket_slot_size);
      EXPECT_EQ(0u, stats->active_bytes);
      EXPECT_EQ(0u, stats->active_count);
      EXPECT_EQ(0u, stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->discardable_bytes);
      EXPECT_EQ(0u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(1u, stats->num_decommitted_slot_spans);
    }
  }

  // This test checks for correct empty slot span list accounting.
  {
    size_t size = PartitionPageSize() - ExtraAllocSize(allocator);
    void* ptr1 = allocator.root()->Alloc(size, type_name);
    void* ptr2 = allocator.root()->Alloc(size, type_name);
    allocator.root()->Free(ptr1);
    allocator.root()->Free(ptr2);

    ClearEmptySlotSpanCache();

    ptr1 = allocator.root()->Alloc(size, type_name);

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

      const PartitionBucketMemoryStats* stats =
          dumper.GetBucketStats(PartitionPageSize());
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_EQ(PartitionPageSize(), stats->bucket_slot_size);
      EXPECT_EQ(PartitionPageSize(), stats->active_bytes);
      EXPECT_EQ(1u, stats->active_count);
      EXPECT_EQ(PartitionPageSize(), stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->discardable_bytes);
      EXPECT_EQ(1u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(1u, stats->num_decommitted_slot_spans);
    }
    allocator.root()->Free(ptr1);
  }

  // This test checks for correct direct mapped accounting.
  {
    size_t size_smaller = BucketIndexLookup::kMaxBucketSize + 1;
    size_t size_bigger = (BucketIndexLookup::kMaxBucketSize * 2) + 1;
    size_t real_size_smaller =
        (size_smaller + SystemPageOffsetMask()) & SystemPageBaseMask();
    size_t real_size_bigger =
        (size_bigger + SystemPageOffsetMask()) & SystemPageBaseMask();
    void* ptr = allocator.root()->Alloc(size_smaller, type_name);
    void* ptr2 = allocator.root()->Alloc(size_bigger, type_name);

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

      const PartitionBucketMemoryStats* stats =
          dumper.GetBucketStats(real_size_smaller);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_TRUE(stats->is_direct_map);
      EXPECT_EQ(real_size_smaller, stats->bucket_slot_size);
      EXPECT_EQ(real_size_smaller, stats->active_bytes);
      EXPECT_EQ(1u, stats->active_count);
      EXPECT_EQ(real_size_smaller, stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->discardable_bytes);
      EXPECT_EQ(1u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);

      stats = dumper.GetBucketStats(real_size_bigger);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_TRUE(stats->is_direct_map);
      EXPECT_EQ(real_size_bigger, stats->bucket_slot_size);
      EXPECT_EQ(real_size_bigger, stats->active_bytes);
      EXPECT_EQ(1u, stats->active_count);
      EXPECT_EQ(real_size_bigger, stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->discardable_bytes);
      EXPECT_EQ(1u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);
    }

    allocator.root()->Free(ptr2);
    allocator.root()->Free(ptr);

    // Whilst we're here, allocate again and free with different ordering to
    // give a workout to our linked list code.
    ptr = allocator.root()->Alloc(size_smaller, type_name);
    ptr2 = allocator.root()->Alloc(size_bigger, type_name);
    allocator.root()->Free(ptr);
    allocator.root()->Free(ptr2);
  }

  // This test checks large-but-not-quite-direct allocations.
  {
    size_t requested_size = 16 * SystemPageSize() + 1;
    void* ptr = allocator.root()->Alloc(requested_size, type_name);

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

      size_t slot_size = SizeToBucketSize(requested_size);
      const PartitionBucketMemoryStats* stats =
          dumper.GetBucketStats(slot_size);
      ASSERT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_FALSE(stats->is_direct_map);
      EXPECT_EQ(slot_size, stats->bucket_slot_size);
      EXPECT_EQ(requested_size + ExtraAllocSize(allocator),
                stats->active_bytes);
      EXPECT_EQ(1u, stats->active_count);
      EXPECT_EQ(slot_size, stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(
          base::bits::AlignDown(slot_size - requested_size, SystemPageSize()),
          stats->discardable_bytes);
      EXPECT_EQ(1u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);
    }

    allocator.root()->Free(ptr);

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_FALSE(dumper.IsMemoryAllocationRecorded());

      size_t slot_size = SizeToBucketSize(requested_size);
      const PartitionBucketMemoryStats* stats =
          dumper.GetBucketStats(slot_size);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_FALSE(stats->is_direct_map);
      EXPECT_EQ(slot_size, stats->bucket_slot_size);
      EXPECT_EQ(0u, stats->active_bytes);
      EXPECT_EQ(0u, stats->active_count);
      EXPECT_EQ(slot_size, stats->resident_bytes);
      EXPECT_EQ(slot_size, stats->decommittable_bytes);
      EXPECT_EQ(0u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(1u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);
    }

    requested_size = 17 * SystemPageSize() + 1;
    void* ptr2 = allocator.root()->Alloc(requested_size, type_name);
    EXPECT_EQ(ptr, ptr2);

    {
      MockPartitionStatsDumper dumper;
      allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                  /*populate_discardable_bytes=*/true, &dumper);
      EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

      size_t slot_size = SizeToBucketSize(requested_size);
      const PartitionBucketMemoryStats* stats =
          dumper.GetBucketStats(slot_size);
      EXPECT_TRUE(stats);
      EXPECT_TRUE(stats->is_valid);
      EXPECT_FALSE(stats->is_direct_map);
      EXPECT_EQ(slot_size, stats->bucket_slot_size);
      EXPECT_EQ(requested_size + ExtraAllocSize(allocator),
                stats->active_bytes);
      EXPECT_EQ(1u, stats->active_count);
      EXPECT_EQ(slot_size, stats->resident_bytes);
      EXPECT_EQ(0u, stats->decommittable_bytes);
      EXPECT_EQ(
          base::bits::AlignDown(slot_size - requested_size, SystemPageSize()),
          stats->discardable_bytes);
      EXPECT_EQ(1u, stats->num_full_slot_spans);
      EXPECT_EQ(0u, stats->num_active_slot_spans);
      EXPECT_EQ(0u, stats->num_empty_slot_spans);
      EXPECT_EQ(0u, stats->num_decommitted_slot_spans);
    }

    allocator.root()->Free(ptr2);
  }
}

// Tests the API to purge freeable memory.
TEST_P(PartitionAllocTest, Purge) {
  char* ptr = static_cast<char*>(
      allocator.root()->Alloc(2048 - ExtraAllocSize(allocator), type_name));
  allocator.root()->Free(ptr);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_FALSE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats = dumper.GetBucketStats(2048);
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(SystemPageSize(), stats->decommittable_bytes);
    EXPECT_EQ(SystemPageSize(), stats->resident_bytes);
  }
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_FALSE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats = dumper.GetBucketStats(2048);
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
    EXPECT_EQ(0u, stats->resident_bytes);
  }
  // Calling purge again here is a good way of testing we didn't mess up the
  // state of the free cache ring.
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);

  // A single-slot but non-direct-mapped allocation size.
  size_t single_slot_size = 512 * 1024;
  ASSERT_GT(single_slot_size, MaxRegularSlotSpanSize());
  ASSERT_LE(single_slot_size, BucketIndexLookup::kMaxBucketSize);
  char* big_ptr =
      static_cast<char*>(allocator.root()->Alloc(single_slot_size, type_name));
  allocator.root()->Free(big_ptr);
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);

  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr - kPointerOffset), false);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(big_ptr - kPointerOffset), false);
}

// Tests that we prefer to allocate into a non-empty partition page over an
// empty one. This is an important aspect of minimizing memory usage for some
// allocation sizes, particularly larger ones.
TEST_P(PartitionAllocTest, PreferActiveOverEmpty) {
  size_t size = (SystemPageSize() * 2) - ExtraAllocSize(allocator);
  // Allocate 3 full slot spans worth of 8192-byte allocations.
  // Each slot span for this size is 16384 bytes, or 1 partition page and 2
  // slots.
  void* ptr1 = allocator.root()->Alloc(size, type_name);
  void* ptr2 = allocator.root()->Alloc(size, type_name);
  void* ptr3 = allocator.root()->Alloc(size, type_name);
  void* ptr4 = allocator.root()->Alloc(size, type_name);
  void* ptr5 = allocator.root()->Alloc(size, type_name);
  void* ptr6 = allocator.root()->Alloc(size, type_name);

  const SlotSpan* slot_span1 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag(), allocator.root());
  const SlotSpan* slot_span2 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr3).StripTag(), allocator.root());
  const SlotSpan* slot_span3 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr6).StripTag(), allocator.root());
  EXPECT_NE(slot_span1, slot_span2);
  EXPECT_NE(slot_span2, slot_span3);
  PartitionBucket* bucket = slot_span1->bucket;
  EXPECT_EQ(slot_span3, bucket->active_slot_spans_head);

  // Free up the 2nd slot in each slot span.
  // This leaves the active list containing 3 slot spans, each with 1 used and 1
  // free slot. The active slot span will be the one containing ptr1.
  allocator.root()->Free(ptr6);
  allocator.root()->Free(ptr4);
  allocator.root()->Free(ptr2);
  EXPECT_EQ(slot_span1, bucket->active_slot_spans_head);

  // Empty the middle slot span in the active list.
  allocator.root()->Free(ptr3);
  EXPECT_EQ(slot_span1, bucket->active_slot_spans_head);

  // Empty the first slot span in the active list -- also the current slot span.
  allocator.root()->Free(ptr1);

  // A good choice here is to re-fill the third slot span since the first two
  // are empty. We used to fail that.
  void* ptr7 = allocator.root()->Alloc(size, type_name);
  PA_EXPECT_PTR_EQ(ptr6, ptr7);
  EXPECT_EQ(slot_span3, bucket->active_slot_spans_head);

  allocator.root()->Free(ptr5);
  allocator.root()->Free(ptr7);
}

// Tests the API to purge discardable memory.
TEST_P(PartitionAllocTest, PurgeDiscardableSecondPage) {
  // Free the second of two 4096 byte allocations and then purge.
  void* ptr1 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  char* ptr2 = static_cast<char*>(allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name));
  allocator.root()->Free(ptr2);
  const SlotSpan* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag(), allocator.root());
  EXPECT_EQ(2u, slot_span->num_unprovisioned_slots);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(SystemPageSize());
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
    EXPECT_EQ(SystemPageSize(), stats->discardable_bytes);
    EXPECT_EQ(SystemPageSize(), stats->active_bytes);
    EXPECT_EQ(2 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr2 - kPointerOffset), true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr2 - kPointerOffset), false);
  EXPECT_EQ(3u, slot_span->num_unprovisioned_slots);

  allocator.root()->Free(ptr1);
}

TEST_P(PartitionAllocTest, PurgeDiscardableFirstPage) {
  // Free the first of two 4096 byte allocations and then purge.
  char* ptr1 = static_cast<char*>(allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name));
  void* ptr2 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  allocator.root()->Free(ptr1);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(SystemPageSize());
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
#if PA_BUILDFLAG(IS_WIN)
    EXPECT_EQ(0u, stats->discardable_bytes);
#else
    EXPECT_EQ(SystemPageSize(), stats->discardable_bytes);
#endif
    EXPECT_EQ(SystemPageSize(), stats->active_bytes);
    EXPECT_EQ(2 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), false);

  allocator.root()->Free(ptr2);
}

TEST_P(PartitionAllocTest, PurgeDiscardableNonPageSizedAlloc) {
  const size_t requested_size = 2.5 * SystemPageSize();
  char* ptr1 = static_cast<char*>(allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name));
  void* ptr2 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  void* ptr3 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  void* ptr4 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  PA_UNSAFE_TODO(memset(ptr1, 'A', requested_size - ExtraAllocSize(allocator)));
  PA_UNSAFE_TODO(memset(ptr2, 'A', requested_size - ExtraAllocSize(allocator)));
  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr2);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(requested_size);
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
#if PA_BUILDFLAG(IS_WIN)
    EXPECT_EQ(3 * SystemPageSize(), stats->discardable_bytes);
#else
    EXPECT_EQ(4 * SystemPageSize(), stats->discardable_bytes);
#endif
    EXPECT_EQ(requested_size * 2, stats->active_bytes);
    EXPECT_EQ(10 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 4)), true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  // Except for Windows, the first page is discardable because the freelist
  // pointer on this page is nullptr. Note that CHECK_PAGE_IN_CORE only executes
  // checks for Linux and ChromeOS, not for Windows.
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), false);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     false);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), false);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 4)), false);

  allocator.root()->Free(ptr3);
  allocator.root()->Free(ptr4);
}

TEST_P(PartitionAllocTest, PurgeDiscardableNonPageSizedAllocOnSlotBoundary) {
  const size_t requested_size = 2.5 * SystemPageSize();
  char* ptr1 = static_cast<char*>(allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name));
  void* ptr2 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  void* ptr3 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  void* ptr4 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  PA_UNSAFE_TODO(memset(ptr1, 'A', requested_size - ExtraAllocSize(allocator)));
  PA_UNSAFE_TODO(memset(ptr2, 'A', requested_size - ExtraAllocSize(allocator)));
  allocator.root()->Free(ptr2);
  allocator.root()->Free(ptr1);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(requested_size);
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
#if PA_BUILDFLAG(IS_WIN)
    EXPECT_EQ(3 * SystemPageSize(), stats->discardable_bytes);
#else
    EXPECT_EQ(4 * SystemPageSize(), stats->discardable_bytes);
#endif
    EXPECT_EQ(requested_size * 2, stats->active_bytes);
    EXPECT_EQ(10 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 4)), true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     false);
  // Except for Windows, the third page is discardable because the freelist
  // pointer on this page is nullptr. Note that CHECK_PAGE_IN_CORE only executes
  // checks for Linux and ChromeOS, not for Windows.
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), false);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), false);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 4)), false);

  allocator.root()->Free(ptr3);
  allocator.root()->Free(ptr4);
}

TEST_P(PartitionAllocTest, PurgeDiscardableManyPages) {
  // On systems with large pages, use less pages because:
  // 1) There must be a bucket for kFirstAllocPages * SystemPageSize(), and
  // 2) On low-end systems, using too many large pages can OOM during the test
  const bool kHasLargePages = SystemPageSize() > 4096;
  const size_t kFirstAllocPages = kHasLargePages ? 32 : 64;
  const size_t kSecondAllocPages = kHasLargePages ? 31 : 61;

  // Detect case (1) from above.
  PA_DCHECK(kFirstAllocPages * SystemPageSize() <=
            BucketIndexLookup::kMaxBucketSize);

  const size_t kDeltaPages = kFirstAllocPages - kSecondAllocPages;

  {
    ScopedPageAllocation p(allocator, kFirstAllocPages);
    p.TouchAllPages();
  }

  ScopedPageAllocation p(allocator, kSecondAllocPages);

  MockPartitionStatsDumper dumper;
  allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                              /*populate_discardable_bytes=*/true, &dumper);
  EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

  const PartitionBucketMemoryStats* stats =
      dumper.GetBucketStats(kFirstAllocPages * SystemPageSize());
  EXPECT_TRUE(stats);
  EXPECT_TRUE(stats->is_valid);
  EXPECT_EQ(0u, stats->decommittable_bytes);
  EXPECT_EQ(kDeltaPages * SystemPageSize(), stats->discardable_bytes);
  EXPECT_EQ(kSecondAllocPages * SystemPageSize(), stats->active_bytes);
  EXPECT_EQ(kFirstAllocPages * SystemPageSize(), stats->resident_bytes);

  for (size_t i = 0; i < kFirstAllocPages; i++) {
    CHECK_PAGE_IN_CORE(p.PageAtIndex(i), true);
  }

  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);

  for (size_t i = 0; i < kSecondAllocPages; i++) {
    CHECK_PAGE_IN_CORE(p.PageAtIndex(i), true);
  }
  for (size_t i = kSecondAllocPages; i < kFirstAllocPages; i++) {
    CHECK_PAGE_IN_CORE(p.PageAtIndex(i), false);
  }
}

TEST_P(PartitionAllocTest, PurgeDiscardableWithFreeListStraightening) {
  // This sub-test tests truncation of the provisioned slots in a trickier
  // case where the freelist is rewritten.
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
  char* ptr1 = static_cast<char*>(allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name));
  void* ptr2 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  void* ptr3 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  void* ptr4 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  PA_UNSAFE_TODO(ptr1[0]) = 'A';
  PA_UNSAFE_TODO(ptr1[SystemPageSize()]) = 'A';
  PA_UNSAFE_TODO(ptr1[SystemPageSize() * 2]) = 'A';
  PA_UNSAFE_TODO(ptr1[SystemPageSize() * 3]) = 'A';
  const SlotSpan* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag(), allocator.root());
  allocator.root()->Free(ptr2);
  allocator.root()->Free(ptr4);
  allocator.root()->Free(ptr1);
  EXPECT_EQ(0u, slot_span->num_unprovisioned_slots);

  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(SystemPageSize());
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
#if PA_BUILDFLAG(IS_WIN)
    EXPECT_EQ(SystemPageSize(), stats->discardable_bytes);
#else
    EXPECT_EQ(2 * SystemPageSize(), stats->discardable_bytes);
#endif
    EXPECT_EQ(SystemPageSize(), stats->active_bytes);
    EXPECT_EQ(4 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  EXPECT_EQ(1u, slot_span->num_unprovisioned_slots);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     false);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), false);

  // Let's check we didn't brick the freelist.
  void* ptr1b = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  PA_EXPECT_PTR_EQ(ptr1, ptr1b);
  void* ptr2b = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  PA_EXPECT_PTR_EQ(ptr2, ptr2b);
  EXPECT_FALSE(slot_span->get_freelist_head());  // ptr4 was unprovisioned
  void* ptr4b = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  PA_EXPECT_PTR_EQ(ptr4, ptr4b);
  EXPECT_FALSE(slot_span->get_freelist_head());

  // Free objects such that they're in this order on the list:
  //   head -> ptr2 -> ptr3 -> ptr1
  // However, ptr4 is still unfreed preventing any unprovisioning.
  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr3);
  allocator.root()->Free(ptr2);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  // Since no slots were unprovisioned, the freelist wasn't modified, and the
  // allocations will happen in LIFO order.
  ptr2b = allocator.root()->Alloc(SystemPageSize() - ExtraAllocSize(allocator),
                                  type_name);
  PA_EXPECT_PTR_EQ(ptr2, ptr2b);
  void* ptr3b = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  PA_EXPECT_PTR_EQ(ptr3, ptr3b);
  ptr1b = allocator.root()->Alloc(SystemPageSize() - ExtraAllocSize(allocator),
                                  type_name);
  PA_EXPECT_PTR_EQ(ptr1, ptr1b);
  EXPECT_FALSE(slot_span->get_freelist_head());

  // Clean up.
  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr2);
  allocator.root()->Free(ptr3);
  allocator.root()->Free(ptr4);
}

TEST_P(PartitionAllocTest, PurgeDiscardableDoubleTruncateFreeList) {
  // This sub-test is similar, but tests a double-truncation.
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
  char* ptr1 = static_cast<char*>(allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name));
  void* ptr2 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  void* ptr3 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  void* ptr4 = allocator.root()->Alloc(
      SystemPageSize() - ExtraAllocSize(allocator), type_name);
  PA_UNSAFE_TODO(ptr1[0]) = 'A';
  PA_UNSAFE_TODO(ptr1[SystemPageSize()]) = 'A';
  PA_UNSAFE_TODO(ptr1[SystemPageSize() * 2]) = 'A';
  PA_UNSAFE_TODO(ptr1[SystemPageSize() * 3]) = 'A';
  const SlotSpan* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag(), allocator.root());
  allocator.root()->Free(ptr4);
  allocator.root()->Free(ptr3);
  EXPECT_EQ(0u, slot_span->num_unprovisioned_slots);

  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(SystemPageSize());
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
    EXPECT_EQ(2 * SystemPageSize(), stats->discardable_bytes);
    EXPECT_EQ(2 * SystemPageSize(), stats->active_bytes);
    EXPECT_EQ(4 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  EXPECT_EQ(2u, slot_span->num_unprovisioned_slots);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     true);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 2)), false);
  CHECK_PAGE_IN_CORE(
      PA_UNSAFE_TODO(ptr1 - kPointerOffset + (SystemPageSize() * 3)), false);

  EXPECT_FALSE(slot_span->get_freelist_head());

  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr2);
}

TEST_P(PartitionAllocTest, PurgeDiscardableSmallSlotsWithTruncate) {
  size_t requested_size = 0.5 * SystemPageSize();
  char* ptr1 = static_cast<char*>(allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name));
  void* ptr2 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  void* ptr3 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  void* ptr4 = allocator.root()->Alloc(
      requested_size - ExtraAllocSize(allocator), type_name);
  allocator.root()->Free(ptr3);
  allocator.root()->Free(ptr4);
  const SlotSpan* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag(), allocator.root());
  EXPECT_EQ(4u, slot_span->num_unprovisioned_slots);
  {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    EXPECT_TRUE(dumper.IsMemoryAllocationRecorded());

    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(requested_size);
    EXPECT_TRUE(stats);
    EXPECT_TRUE(stats->is_valid);
    EXPECT_EQ(0u, stats->decommittable_bytes);
    EXPECT_EQ(SystemPageSize(), stats->discardable_bytes);
    EXPECT_EQ(requested_size * 2, stats->active_bytes);
    EXPECT_EQ(2 * SystemPageSize(), stats->resident_bytes);
  }
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     true);
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset), true);
  CHECK_PAGE_IN_CORE(PA_UNSAFE_TODO(ptr1 - kPointerOffset + SystemPageSize()),
                     false);
  EXPECT_EQ(6u, slot_span->num_unprovisioned_slots);

  allocator.root()->Free(ptr1);
  allocator.root()->Free(ptr2);
}

TEST_P(PartitionAllocTest, ActiveListMaintenance) {
  size_t size = SystemPageSize() - ExtraAllocSize(allocator);
  size_t real_size = size + ExtraAllocSize(allocator);
  size_t bucket_index =
      PartitionRoot::SizeToBucketIndex(real_size, GetBucketDistribution());
  PartitionRoot::Bucket* bucket =
      PA_UNSAFE_TODO(&allocator.root()->buckets_[bucket_index]);
  ASSERT_EQ(bucket->slot_size, real_size);
  size_t slots_per_span = bucket->num_system_pages_per_slot_span;

  // Make 10 full slot spans.
  constexpr int kSpans = 10;
  std::vector<std::vector<void*>> allocated_memory_spans(kSpans);
  for (int span_index = 0; span_index < kSpans; span_index++) {
    for (size_t i = 0; i < slots_per_span; i++) {
      allocated_memory_spans[span_index].push_back(
          allocator.root()->Alloc(size));
    }
  }

  // Free one entry in the middle span, creating a partial slot span.
  constexpr size_t kSpanIndex = 5;
  allocator.root()->Free(allocated_memory_spans[kSpanIndex].back());
  allocated_memory_spans[kSpanIndex].pop_back();

  // Empty the last slot span.
  for (void* ptr : allocated_memory_spans[kSpans - 1]) {
    allocator.root()->Free(ptr);
  }
  allocated_memory_spans.pop_back();

  // The active list now is:
  // Partial -> Empty -> Full -> Full -> ... -> Full
  {
    ScopedGuard locker{PartitionRootLock(allocator.root())};
    bucket->MaintainActiveList(allocator.root());
  }

  // Only one entry in the active list.
  ASSERT_NE(bucket->active_slot_spans_head, SlotSpan::get_sentinel_slot_span());
  EXPECT_FALSE(bucket->active_slot_spans_head->next_slot_span);

  // The empty list has 1 entry.
  ASSERT_NE(bucket->empty_slot_spans_head, SlotSpan::get_sentinel_slot_span());
  EXPECT_FALSE(bucket->empty_slot_spans_head->next_slot_span);

  // The rest are full slot spans.
  EXPECT_EQ(8u, bucket->num_full_slot_spans);

  // Free all memory.
  for (const auto& span : allocated_memory_spans) {
    for (void* ptr : span) {
      allocator.root()->Free(ptr);
    }
  }
}

TEST_P(PartitionAllocTest, ReallocMovesCookie) {
  // Resize so as to be sure to hit a "resize in place" case, and ensure that
  // use of the entire result is compatible with the debug mode's cookie, even
  // when the bucket size is large enough to span more than one partition page
  // and we can track the "raw" size. See https://crbug.com/709271
  static const size_t kSize = MaxRegularSlotSpanSize();
  void* ptr = allocator.root()->Alloc(kSize + 1, type_name);
  EXPECT_TRUE(ptr);

  PA_UNSAFE_TODO(memset(ptr, 0xbd, kSize + 1));
  ptr = allocator.root()->Realloc(ptr, kSize + 2, type_name);
  EXPECT_TRUE(ptr);

  PA_UNSAFE_TODO(memset(ptr, 0xbd, kSize + 2));
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, SmallReallocDoesNotMoveTrailingCookie) {
  // For crbug.com/781473
  static constexpr size_t kSize = 264;
  void* ptr = allocator.root()->Alloc(kSize, type_name);
  EXPECT_TRUE(ptr);

  ptr = allocator.root()->Realloc(ptr, kSize + 16, type_name);
  EXPECT_TRUE(ptr);

  allocator.root()->Free(ptr);
}

namespace {

struct SingleSlotNormalBucketRange {
  size_t slot_size = 0;
  size_t min_pages = 0;
  size_t max_pages = 0;
};

class ScopedReallocatableBuffer {
 public:
  ScopedReallocatableBuffer(PartitionRoot* root, size_t initial_size)
      : root_(root),
        ptr_(
            static_cast<unsigned char*>(root_->Alloc(initial_size, type_name))),
        size_(ptr_ ? initial_size : 0) {}

  ~ScopedReallocatableBuffer() {
    if (ptr_) {
      root_->Free(ptr_);
    }
  }

  ScopedReallocatableBuffer(const ScopedReallocatableBuffer&) = delete;
  ScopedReallocatableBuffer& operator=(const ScopedReallocatableBuffer&) =
      delete;

  unsigned char* get() const { return ptr_; }

  base::span<unsigned char> AsSpan() const {
    // SAFETY: `PartitionRoot::Alloc()` and `PartitionRoot::Realloc()` return
    // raw pointers rather than spans; `ptr_` points to a live allocation from
    // `root_` with at least `size_` usable bytes (or is null when `size_ ==
    // 0`).
    return PA_UNSAFE_BUFFERS(base::span(ptr_, size_));
  }

  unsigned char* Realloc(size_t new_size) {
    auto* resized =
        static_cast<unsigned char*>(root_->Realloc(ptr_, new_size, type_name));
    if (resized || new_size == 0) {
      ptr_ = resized;
      size_ = resized ? new_size : 0;
    }
    return resized;
  }

  void* PageAtIndex(size_t page) const {
    return reinterpret_cast<void*>(UntagPtr(ptr_) - kPointerOffset +
                                   (page * SystemPageSize()));
  }

 private:
  PartitionRoot* const root_;
  unsigned char* ptr_;
  size_t size_;
};

class ConcurrentInPlaceReallocDelegate
    : public base::PlatformThreadForTesting::Delegate {
 public:
  ConcurrentInPlaceReallocDelegate(PartitionRoot* root,
                                   SingleSlotNormalBucketRange range,
                                   std::atomic<int>& started_threads,
                                   std::atomic<bool>& stop,
                                   std::atomic<size_t>& completed_cycles,
                                   std::atomic<bool>& mismatch_detected)
      : root_(root),
        range_(range),
        started_threads_(started_threads),
        stop_(stop),
        completed_cycles_(completed_cycles),
        mismatch_detected_(mismatch_detected) {}

  void ThreadMain() override {
    constexpr unsigned char kPattern = 0xA5;
    const size_t min_size =
        root_->AdjustSizeForExtrasSubtract(range_.min_pages * SystemPageSize());
    started_threads_.fetch_add(1, std::memory_order_release);

    while (!stop_.load(std::memory_order_relaxed) &&
           !mismatch_detected_.load(std::memory_order_relaxed)) {
      ScopedReallocatableBuffer alloc(root_, min_size);
      unsigned char* bytes = alloc.get();
      if (!bytes) {
        mismatch_detected_.store(true, std::memory_order_relaxed);
        break;
      }
      size_t current_size = min_size;
      std::ranges::fill(alloc.AsSpan(), kPattern);

      bool failed = false;
      for (size_t pages = range_.min_pages + 1; pages <= range_.max_pages;
           ++pages) {
        const size_t next_size =
            root_->AdjustSizeForExtrasSubtract(pages * SystemPageSize());
        unsigned char* resized = alloc.Realloc(next_size);
        if (UntagPtr(resized) != UntagPtr(bytes)) {
          mismatch_detected_.store(true, std::memory_order_relaxed);
          failed = true;
          break;
        }
        bytes = resized;
        std::ranges::fill(alloc.AsSpan().subspan(current_size), kPattern);
        current_size = next_size;
      }

      if (!failed) {
        for (unsigned char byte : alloc.AsSpan()) {
          if (byte != kPattern) {
            mismatch_detected_.store(true, std::memory_order_relaxed);
            failed = true;
            break;
          }
        }
      }

      if (!failed) {
        unsigned char* shrunk = alloc.Realloc(min_size);
        if (UntagPtr(shrunk) != UntagPtr(bytes)) {
          mismatch_detected_.store(true, std::memory_order_relaxed);
          failed = true;
        } else {
          for (unsigned char byte : alloc.AsSpan()) {
            if (byte != kPattern) {
              mismatch_detected_.store(true, std::memory_order_relaxed);
              break;
            }
          }
        }
      }

      completed_cycles_.fetch_add(1, std::memory_order_relaxed);
    }
  }

 private:
  PartitionRoot* const root_;
  const SingleSlotNormalBucketRange range_;
  std::atomic<int>& started_threads_;
  std::atomic<bool>& stop_;
  std::atomic<size_t>& completed_cycles_;
  std::atomic<bool>& mismatch_detected_;
};

}  // namespace

TEST_P(PartitionAllocTest, InPlaceReallocAndPurgeForSingleSlotNormalBuckets) {
  std::vector<SingleSlotNormalBucketRange> ranges;
  size_t prev_slot_size = 0;
  for (size_t i = 0; i < BucketIndexLookup::kNumBuckets; ++i) {
    const auto& bucket = allocator.root()->buckets_[i];
    if (!bucket.is_valid() || bucket.is_direct_mapped() ||
        SizeToIndex(bucket.slot_size) != i) {
      continue;
    }
    if (bucket.CanStoreRawSize() && prev_slot_size > 0 &&
        bucket.slot_size - prev_slot_size >= 2 * SystemPageSize()) {
      const size_t min_pages = (prev_slot_size / SystemPageSize()) + 1;
      const size_t max_pages = bucket.slot_size / SystemPageSize();
      if (min_pages < max_pages &&
          SizeToIndex(min_pages * SystemPageSize()) == i &&
          SizeToIndex(max_pages * SystemPageSize()) == i) {
        ranges.push_back({
            .slot_size = bucket.slot_size,
            .min_pages = min_pages,
            .max_pages = max_pages,
        });
      }
    }
    prev_slot_size = bucket.slot_size;
  }
  if (ranges.empty() && SystemPageSize() >= 65536 &&
      GetBucketDistribution() == BucketDistribution::kDenser) {
    // With 64 KiB system pages under the denser bucket distribution, the
    // maximum normal-bucket step up to `kMaxBucketSize` is 64 KiB (1 system
    // page), so no normal bucket spans multiple page counts.
    GTEST_SKIP();
  }
  ASSERT_FALSE(ranges.empty());

  const SingleSlotNormalBucketRange target = ranges.front();
  const size_t min_size = allocator.root()->AdjustSizeForExtrasSubtract(
      target.min_pages * SystemPageSize());
  const size_t max_size = allocator.root()->AdjustSizeForExtrasSubtract(
      target.max_pages * SystemPageSize());

  const auto expect_bucket_stats = [&](size_t expected_discardable_bytes,
                                       size_t expected_active_bytes) {
    MockPartitionStatsDumper dumper;
    allocator.root()->DumpStats("mock_allocator", /*is_light_dump=*/false,
                                /*populate_discardable_bytes=*/true, &dumper);
    const PartitionBucketMemoryStats* stats =
        dumper.GetBucketStats(target.slot_size);
    ASSERT_TRUE(stats);
    EXPECT_EQ(expected_discardable_bytes, stats->discardable_bytes);
    EXPECT_EQ(expected_active_bytes, stats->active_bytes);
  };

  // 1. Verify in-place growth updates raw size so subsequent purging preserves
  // all grown pages.
  {
    allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
    ScopedReallocatableBuffer alloc(allocator.root(), min_size);
    unsigned char* const ptr = alloc.get();
    ASSERT_TRUE(ptr);
    const SlotSpan* slot_span = SlotSpan::FromSlotStart(
        SlotStart::Unchecked(ptr).StripTag(), allocator.root());
    ASSERT_TRUE(slot_span->CanStoreRawSize());
    ASSERT_FALSE(slot_span->bucket->is_direct_mapped());
    ASSERT_EQ(slot_span, slot_span->bucket->active_slot_spans_head);
    ASSERT_FALSE(slot_span->marked_full);
    std::ranges::fill(alloc.AsSpan(), 0x5Au);

    ASSERT_NO_FATAL_FAILURE(expect_bucket_stats(
        (target.max_pages - target.min_pages) * SystemPageSize(),
        target.min_pages * SystemPageSize()));

    unsigned char* grown = alloc.Realloc(max_size);
    ASSERT_EQ(UntagPtr(ptr), UntagPtr(grown));
    std::ranges::fill(alloc.AsSpan().subspan(min_size), 0xA5u);
    ASSERT_EQ(slot_span, slot_span->bucket->active_slot_spans_head);
    ASSERT_FALSE(slot_span->marked_full);

    ASSERT_NO_FATAL_FAILURE(expect_bucket_stats(0u, target.slot_size));

    allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
    for (size_t page = 0; page < target.max_pages; ++page) {
      CHECK_PAGE_IN_CORE(alloc.PageAtIndex(page), true);
    }
    const base::span<const unsigned char> grown_bytes = alloc.AsSpan();
    for (size_t i = 0; i < min_size; ++i) {
      if (grown_bytes[i] != 0x5Au) {
        ADD_FAILURE() << "Unexpected initial byte at offset " << i;
        break;
      }
    }
    for (size_t i = min_size; i < max_size; ++i) {
      if (grown_bytes[i] != 0xA5u) {
        ADD_FAILURE() << "Unexpected grown byte at offset " << i;
        break;
      }
    }
  }

  // 2. Verify in-place shrink updates raw size so subsequent purging discards
  // trailing unused pages while preserving live bytes.
  {
    allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
    ScopedReallocatableBuffer alloc(allocator.root(), max_size);
    unsigned char* const ptr = alloc.get();
    ASSERT_TRUE(ptr);
    const SlotSpan* slot_span = SlotSpan::FromSlotStart(
        SlotStart::Unchecked(ptr).StripTag(), allocator.root());
    ASSERT_TRUE(slot_span->CanStoreRawSize());
    ASSERT_FALSE(slot_span->bucket->is_direct_mapped());
    ASSERT_EQ(slot_span, slot_span->bucket->active_slot_spans_head);
    ASSERT_FALSE(slot_span->marked_full);
    std::ranges::fill(alloc.AsSpan(), 0x5Au);
    for (size_t page = 0; page < target.max_pages; ++page) {
      CHECK_PAGE_IN_CORE(alloc.PageAtIndex(page), true);
    }

    unsigned char* shrunk = alloc.Realloc(min_size);
    ASSERT_EQ(UntagPtr(ptr), UntagPtr(shrunk));
    ASSERT_EQ(slot_span, slot_span->bucket->active_slot_spans_head);
    ASSERT_FALSE(slot_span->marked_full);

    ASSERT_NO_FATAL_FAILURE(expect_bucket_stats(
        (target.max_pages - target.min_pages) * SystemPageSize(),
        target.min_pages * SystemPageSize()));

    allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
    for (size_t page = 0; page < target.min_pages; ++page) {
      CHECK_PAGE_IN_CORE(alloc.PageAtIndex(page), true);
    }
    for (size_t page = target.min_pages; page < target.max_pages; ++page) {
      CHECK_PAGE_IN_CORE(alloc.PageAtIndex(page), false);
    }
    const base::span<const unsigned char> shrunk_bytes = alloc.AsSpan();
    for (size_t i = 0; i < min_size; ++i) {
      if (shrunk_bytes[i] != 0x5Au) {
        ADD_FAILURE() << "Unexpected retained byte at offset " << i;
        break;
      }
    }
  }

  // Newly spawned worker threads do not inherit per-thread PKRU permissions for
  // pkey-isolated pools.
  if (UseThreadIsolatedPool()) {
    return;
  }

  // 3. Verify concurrent in-place growth/shrink and background purging never
  // discard live pages or overwrite trailing cookies. Assign distinct buckets
  // across workers when available so allocations do not immediately evict each
  // other from `active_slot_spans_head` before `PurgeMemory()` visits them.
  std::atomic<int> started_threads{0};
  std::atomic<bool> stop{false};
  std::atomic<size_t> completed_cycles{0};
  std::atomic<bool> mismatch_detected{false};

  constexpr size_t kNumThreads = 4;
  std::vector<std::unique_ptr<ConcurrentInPlaceReallocDelegate>> delegates;
  delegates.reserve(kNumThreads);
  for (size_t i = 0; i < kNumThreads; ++i) {
    delegates.push_back(std::make_unique<ConcurrentInPlaceReallocDelegate>(
        allocator.root(), ranges[i % ranges.size()], started_threads, stop,
        completed_cycles, mismatch_detected));
  }

  std::array<base::PlatformThreadHandle, kNumThreads> handles{};
  size_t created_threads = 0;
  for (size_t i = 0; i < kNumThreads; ++i) {
    if (!base::PlatformThreadForTesting::Create(0, delegates[i].get(),
                                                &handles[i])) {
      break;
    }
    ++created_threads;
  }
  if (created_threads < kNumThreads) {
    stop.store(true, std::memory_order_relaxed);
    for (size_t i = 0; i < created_threads; ++i) {
      base::PlatformThreadForTesting::Join(handles[i]);
    }
    FAIL() << "Failed to create worker threads";
  }
  while (started_threads.load(std::memory_order_acquire) <
         static_cast<int>(kNumThreads)) {
    base::PlatformThreadForTesting::YieldCurrentThread();
  }

  constexpr size_t kMinPurgeLoops = 400;
  constexpr size_t kMinWorkerCycles = 200;
  for (size_t i = 0;
       (i < kMinPurgeLoops ||
        completed_cycles.load(std::memory_order_relaxed) < kMinWorkerCycles) &&
       !mismatch_detected.load(std::memory_order_relaxed);
       ++i) {
    allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  }

  stop.store(true, std::memory_order_relaxed);
  for (auto& handle : handles) {
    base::PlatformThreadForTesting::Join(handle);
  }

  EXPECT_FALSE(mismatch_detected.load(std::memory_order_relaxed));
}

namespace {

class ConcurrentExternalUsableSizeReaderDelegate
    : public base::PlatformThreadForTesting::Delegate {
 public:
  ConcurrentExternalUsableSizeReaderDelegate(const void* ptr,
                                             const SlotSpan* slot_span,
                                             size_t min_size,
                                             size_t max_size,
                                             std::atomic<int>& started_threads,
                                             std::atomic<bool>& stop,
                                             std::atomic<bool>& invalid_read)
      : ptr_(ptr),
        slot_span_(slot_span),
        min_size_(min_size),
        max_size_(max_size),
        started_threads_(started_threads),
        stop_(stop),
        invalid_read_(invalid_read) {}

  void ThreadMain() override {
    started_threads_.fetch_add(1, std::memory_order_release);
    while (!stop_.load(std::memory_order_relaxed) &&
           !invalid_read_.load(std::memory_order_relaxed)) {
      if (!slot_span_->CanStoreRawSize()) {
        invalid_read_.store(true, std::memory_order_relaxed);
        break;
      }
      const size_t usable_size = PartitionRoot::GetExternalUsableSize(ptr_);
      if (usable_size != min_size_ && usable_size != max_size_) {
        invalid_read_.store(true, std::memory_order_relaxed);
        break;
      }
    }
  }

 private:
  const void* const ptr_;
  const SlotSpan* const slot_span_;
  const size_t min_size_;
  const size_t max_size_;
  std::atomic<int>& started_threads_;
  std::atomic<bool>& stop_;
  std::atomic<bool>& invalid_read_;
};

}  // namespace

TEST_P(PartitionAllocTest, SlotSpanRawSizeThreadSafety) {
  size_t target_slot_size = 0;
  size_t min_pages = 0;
  size_t max_pages = 0;
  size_t prev_slot_size = 0;
  for (size_t i = 0; i < BucketIndexLookup::kNumBuckets; ++i) {
    const auto& bucket = allocator.root()->buckets_[i];
    if (!bucket.is_valid() || bucket.is_direct_mapped() ||
        SizeToIndex(bucket.slot_size) != i) {
      continue;
    }
    if (bucket.CanStoreRawSize() && prev_slot_size > 0 &&
        bucket.slot_size - prev_slot_size >= 2 * SystemPageSize()) {
      const size_t candidate_min = (prev_slot_size / SystemPageSize()) + 1;
      const size_t candidate_max = bucket.slot_size / SystemPageSize();
      if (candidate_min < candidate_max &&
          SizeToIndex(candidate_min * SystemPageSize()) == i &&
          SizeToIndex(candidate_max * SystemPageSize()) == i) {
        target_slot_size = bucket.slot_size;
        min_pages = candidate_min;
        max_pages = candidate_max;
        break;
      }
    }
    prev_slot_size = bucket.slot_size;
  }
  if (!target_slot_size && SystemPageSize() >= 65536 &&
      GetBucketDistribution() == BucketDistribution::kDenser) {
    GTEST_SKIP();
  }
  ASSERT_GT(target_slot_size, 0u);

  const size_t min_size = allocator.root()->AdjustSizeForExtrasSubtract(
      min_pages * SystemPageSize());
  const size_t max_size = allocator.root()->AdjustSizeForExtrasSubtract(
      max_pages * SystemPageSize());

  ScopedReallocatableBuffer alloc(allocator.root(), min_size);
  ASSERT_TRUE(alloc.get());
  const SlotSpan* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(alloc.get()).StripTag(), allocator.root());
  ASSERT_TRUE(slot_span->CanStoreRawSize());

  {
    ScopedGuard locker{PartitionRootLock(allocator.root())};
    EXPECT_EQ(allocator.root()->AdjustSizeForExtrasAdd(min_size),
              slot_span->GetRawSize(allocator.root()));
    EXPECT_EQ(slot_span->GetRawSize(allocator.root()),
              slot_span->GetRawSizeUnsynchronized());
  }

  if (UseThreadIsolatedPool()) {
    return;
  }

  // Concurrent unlocked readers query `CanStoreRawSize()` and
  // `GetExternalUsableSize()` while the owning thread toggles in-place
  // `Realloc()` (`SetRawSize()`) and `PurgeMemory()` (`MaintainActiveList()`,
  // which flips `marked_full` on single-slot spans).
  std::atomic<int> started_threads{0};
  std::atomic<bool> stop{false};
  std::atomic<bool> invalid_read{false};

  constexpr size_t kNumReaders = 2;
  std::vector<std::unique_ptr<ConcurrentExternalUsableSizeReaderDelegate>>
      delegates;
  delegates.reserve(kNumReaders);
  for (size_t i = 0; i < kNumReaders; ++i) {
    delegates.push_back(
        std::make_unique<ConcurrentExternalUsableSizeReaderDelegate>(
            alloc.get(), slot_span, min_size, max_size, started_threads, stop,
            invalid_read));
  }

  std::array<base::PlatformThreadHandle, kNumReaders> handles{};
  size_t created_threads = 0;
  for (size_t i = 0; i < kNumReaders; ++i) {
    if (!base::PlatformThreadForTesting::Create(0, delegates[i].get(),
                                                &handles[i])) {
      break;
    }
    ++created_threads;
  }
  if (created_threads < kNumReaders) {
    stop.store(true, std::memory_order_relaxed);
    for (size_t i = 0; i < created_threads; ++i) {
      base::PlatformThreadForTesting::Join(handles[i]);
    }
    FAIL() << "Failed to create reader threads";
  }
  while (started_threads.load(std::memory_order_acquire) <
         static_cast<int>(kNumReaders)) {
    base::PlatformThreadForTesting::YieldCurrentThread();
  }

  unsigned char* const initial_ptr = alloc.get();
  for (size_t i = 0; i < 500 && !invalid_read.load(std::memory_order_relaxed);
       ++i) {
    const size_t target_size = (i % 2 == 0) ? max_size : min_size;
    ASSERT_EQ(UntagPtr(initial_ptr), UntagPtr(alloc.Realloc(target_size)));
    if (i % 16 == 0) {
      allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
    }
  }

  stop.store(true, std::memory_order_relaxed);
  for (auto& handle : handles) {
    base::PlatformThreadForTesting::Join(handle);
  }
  EXPECT_FALSE(invalid_read.load(std::memory_order_relaxed));
}

TEST_P(PartitionAllocTest, ZeroFill) {
  static constexpr size_t kAllZerosSentinel =
      std::numeric_limits<size_t>::max();
  for (size_t size : kTestSizes) {
    char* p = static_cast<char*>(
        allocator.root()->Alloc<AllocFlags::kZeroFill>(size));
    size_t non_zero_position = kAllZerosSentinel;
    for (size_t i = 0; i < size; ++i) {
      if (0 != PA_UNSAFE_TODO(p[i])) {
        non_zero_position = i;
        break;
      }
    }
    EXPECT_EQ(kAllZerosSentinel, non_zero_position)
        << "test allocation size: " << size;
    allocator.root()->Free(p);
  }

  for (int i = 0; i < 10; ++i) {
    SCOPED_TRACE(i);
    AllocateRandomly<AllocFlags::kZeroFill>(allocator.root(), 250,
                                            GetParam().free_func);
  }
}

TEST_P(PartitionAllocWithSizedFreeTest, SchedulerLoopQuarantine) {
  internal::ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch(
      allocator.root());

  for (size_t size : kTestSizes) {
    SCOPED_TRACE(size);

    ASSERT_GT(branch.GetCapacityInBytes(), size);

    void* object = allocator.root()->Alloc(size);
    allocator.root()->Free<FreeFlags::kSchedulerLoopQuarantine>(object);

    if (size <= BucketIndexLookup::kMaxBucketSize) {
      ASSERT_TRUE(branch.IsQuarantined(object));
    } else {
      // Direct-mapped allocations should not be quarantined.
      ASSERT_FALSE(branch.IsQuarantined(object));
    }
  }

  for (int i = 0; i < 10; ++i) {
    SCOPED_TRACE(i);
    AllocateRandomly<AllocFlags::kNone, FreeFlags::kSchedulerLoopQuarantine>(
        allocator.root(), 250, GetParam().free_func);
  }

  branch.Purge();
}

// Ensures `Free<kSchedulerLoopQuarantine>` works as `Free<kNone>` if disabled.
// See: https://crbug.com/324994233.
TEST_P(PartitionAllocTest, SchedulerLoopQuarantineDisabled) {
  PartitionOptions opts = GetCommonPartitionOptions();
  opts.scheduler_loop_quarantine_global_config = {};
  opts.thread_cache = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(opts, {});

  // This allocation is required to prevent slot span from being empty and
  // decomitted.
  void* ptr_to_keep_slot_span = root->Alloc(kTestAllocSize, type_name);
  void* ptr = root->Alloc(kTestAllocSize, type_name);

  auto* slot_span =
      SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(), root.get());
  root->Free<FreeFlags::kSchedulerLoopQuarantine>(ptr);

  // The object should be freed immediately.
  EXPECT_EQ(SlotStart::Unchecked(ptr).StripTag().value(),
            UntagPtr(slot_span->get_freelist_head()));

  root->Free(ptr_to_keep_slot_span);
}

TEST_P(PartitionAllocTest, IntendedLeak) {
  PartitionOptions opts = GetCommonPartitionOptions();
  opts.thread_cache = PartitionOptions::kDisabled;
  opts.backup_ref_ptr = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(opts, {});

  // This allocation is required to prevent slot span from being empty and
  // decomitted. Because we want to confirm `ptr` will not be appended to a free
  // list, but decomitting a page also seems that `ptr` is not in a free list.
  void* ptr_to_keep_slot_span = root->Alloc(kTestAllocSize, type_name);
  void* ptr = root->Alloc(kTestAllocSize, type_name);

  // Fill the memory region with any different value from kTypeId or
  // kFreedBytes to see what code zaps the memory region. E.g. kFreedBytes means
  // DebugMemset() with EXPENSIVE_DCHECKS_ARE_ON.
  constexpr const uint8_t kAnyDummyValue = 0x12u;
  PA_UNSAFE_TODO(memset(ptr, kAnyDummyValue, kTestAllocSize));

  // Remember `total_intended_leak_bytes` of the custom root.
  SimplePartitionStatsDumper dumper;
  root->DumpStats("CustomTestRoot", true, false, &dumper);
  uint64_t total_intended_leak_bytes = dumper.stats().total_intended_leak_bytes;

  auto* slot_span =
      SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(), root.get());

  constexpr const uint64_t kTypeId = 0xDEADBEAFu;
  root->Free<FreeFlags::kIntendedLeak>(ptr, FreeTypeIdHint{kTypeId});

  // Leaked objects will be never found in the freelist of the `slot_span`.
  EXPECT_NE(SlotStart::Unchecked(ptr).StripTag().value(),
            UntagPtr(slot_span->get_freelist_head()));

  // The `ptr` must be zapped.
  uint64_t value_after_intended_leaked = *reinterpret_cast<uint64_t*>(ptr);
  EXPECT_EQ(value_after_intended_leaked & kIntendedLeakQuarantineMask,
            kIntendedLeakQuarantineMarker);
  EXPECT_EQ((value_after_intended_leaked & ~kIntendedLeakQuarantineMask) >> 8u,
            kTypeId);

  // Compare `total_intended_leak_bytes` between before and after
  // `Free<kIntendedLeak>`.
  root->DumpStats("CustomTestRoot", true, false, &dumper);
  EXPECT_EQ(dumper.stats().total_intended_leak_bytes,
            total_intended_leak_bytes + slot_span->bucket->slot_size);

  root->Free(ptr_to_keep_slot_span);
  // Normal objects will be found in the freelist of the `slot_span`.
  // Because of leaked objects, `num_allocated` of the `slot_span` will
  // never be equal to 0, the page will not be decommitted.
  EXPECT_EQ(SlotStart::Unchecked(ptr_to_keep_slot_span).StripTag().value(),
            UntagPtr(slot_span->get_freelist_head()));
}

TEST_P(PartitionAllocTest, IntendedLeakWithoutTypeIdHint) {
  PartitionOptions opts = GetCommonPartitionOptions();
  opts.thread_cache = PartitionOptions::kDisabled;
  opts.backup_ref_ptr = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(opts, {});

  void* ptr_to_keep_slot_span = root->Alloc(kTestAllocSize, type_name);
  void* ptr = root->Alloc(kTestAllocSize, type_name);

  constexpr const uint8_t kAnyDummyValue = 0x12u;
  PA_UNSAFE_TODO(memset(ptr, kAnyDummyValue, kTestAllocSize));

  auto* slot_span =
      SlotSpan::FromSlotStart(SlotStart::Unchecked(ptr).StripTag(), root.get());

  root->Free<FreeFlags::kIntendedLeak>(ptr);

  EXPECT_NE(SlotStart::Unchecked(ptr).StripTag().value(),
            UntagPtr(slot_span->get_freelist_head()));

  uint64_t value_after_intended_leaked = *reinterpret_cast<uint64_t*>(ptr);
  EXPECT_EQ(value_after_intended_leaked & internal::kIntendedLeakQuarantineMask,
            internal::kIntendedLeakQuarantineMarker);
  EXPECT_EQ(
      (value_after_intended_leaked & ~internal::kIntendedLeakQuarantineMask) >>
          8u,
      internal::kIntendedLeakUnknownTypeId);

  root->Free(ptr_to_keep_slot_span);
}

TEST_P(PartitionAllocTest, IntendedLeakFromOwningRoot) {
  PartitionOptions leak_opts = GetCommonPartitionOptions();
  leak_opts.thread_cache = PartitionOptions::kDisabled;
  leak_opts.backup_ref_ptr = PartitionOptions::kDisabled;
  leak_opts.intended_leak = PartitionOptions::kEnabled;
  std::unique_ptr<PartitionRoot> leak_root =
      CreateCustomTestRoot(leak_opts, {});

  void* leak_ptr_to_keep = leak_root->Alloc(kTestAllocSize, type_name);
  void* leak_ptr = leak_root->Alloc(kTestAllocSize, type_name);

  constexpr const uint8_t kAnyDummyValue = 0x12u;
  PA_UNSAFE_TODO(memset(leak_ptr, kAnyDummyValue, kTestAllocSize));

  // Flagless FreeInUnknownRoot should retire the slot because leak_root has
  // intended_leak enabled.
  PartitionRoot::FreeInUnknownRoot(leak_ptr);

  uint64_t value_after_leak = *reinterpret_cast<uint64_t*>(leak_ptr);
  EXPECT_EQ(value_after_leak & internal::kIntendedLeakQuarantineMask,
            internal::kIntendedLeakQuarantineMarker);
  EXPECT_EQ((value_after_leak & ~internal::kIntendedLeakQuarantineMask) >> 8u,
            internal::kIntendedLeakUnknownTypeId);

  // The retired slot must not be returned to the freelist.
  auto* slot_span = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(leak_ptr).StripTag(), leak_root.get());
  EXPECT_NE(SlotStart::Unchecked(leak_ptr).StripTag().value(),
            UntagPtr(slot_span->get_freelist_head()));

  // Ordinary root recycles freed slots.
  PartitionOptions normal_opts = GetCommonPartitionOptions();
  normal_opts.thread_cache = PartitionOptions::kDisabled;
  normal_opts.backup_ref_ptr = PartitionOptions::kDisabled;
  normal_opts.intended_leak = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> normal_root =
      CreateCustomTestRoot(normal_opts, {});

  void* normal_ptr = normal_root->Alloc(kTestAllocSize, type_name);
  PartitionRoot::FreeInUnknownRoot(normal_ptr);
  void* recycled_ptr = normal_root->Alloc(kTestAllocSize, type_name);
  EXPECT_EQ(UntagPtr(recycled_ptr), UntagPtr(normal_ptr));

  leak_root->Free(leak_ptr_to_keep);
  normal_root->Free(recycled_ptr);
}

TEST_P(PartitionAllocTest, ReallocFromIntendedLeakRoot) {
  PartitionOptions leak_opts = GetCommonPartitionOptions();
  leak_opts.thread_cache = PartitionOptions::kDisabled;
  leak_opts.backup_ref_ptr = PartitionOptions::kDisabled;
  leak_opts.intended_leak = PartitionOptions::kEnabled;
  std::unique_ptr<PartitionRoot> leak_root =
      CreateCustomTestRoot(leak_opts, {});

  PartitionOptions normal_opts = GetCommonPartitionOptions();
  normal_opts.thread_cache = PartitionOptions::kDisabled;
  normal_opts.backup_ref_ptr = PartitionOptions::kDisabled;
  normal_opts.intended_leak = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> normal_root =
      CreateCustomTestRoot(normal_opts, {});

  void* normal_ptr = normal_root->Alloc(kTestAllocSize, type_name);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(normal_ptr), normal_root.get());

  void* leak_ptr = leak_root->Alloc(kTestAllocSize, type_name);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(leak_ptr), leak_root.get());

  // Realloc of an intended-leak pointer on an ordinary root keeps it in the
  // intended-leak root.
  void* realloc_hardened =
      normal_root->Realloc(leak_ptr, kTestAllocSize * 2, type_name);
  EXPECT_NE(realloc_hardened, nullptr);
  EXPECT_NE(realloc_hardened, leak_ptr);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(realloc_hardened),
            leak_root.get());
  // The moved-from slot is intended-leaked too.
  EXPECT_EQ(*reinterpret_cast<uint64_t*>(tagging::LoadTagFromMemory(leak_ptr)) &
                internal::kIntendedLeakQuarantineMask,
            internal::kIntendedLeakQuarantineMarker);

  // Freeing the reallocated slot intended-leaks it.
  PartitionRoot::FreeInUnknownRoot(realloc_hardened);
  // Accessing memory after free requires a retag.
  realloc_hardened = tagging::LoadTagFromMemory(realloc_hardened);
  uint64_t value_after_leak = *reinterpret_cast<uint64_t*>(realloc_hardened);
  EXPECT_EQ(value_after_leak & internal::kIntendedLeakQuarantineMask,
            internal::kIntendedLeakQuarantineMarker);
  EXPECT_EQ((value_after_leak & ~internal::kIntendedLeakQuarantineMask) >> 8u,
            internal::kIntendedLeakUnknownTypeId);

  // Realloc of a normal pointer on an ordinary root stays recyclable.
  void* realloc_normal =
      normal_root->Realloc(normal_ptr, kTestAllocSize * 2, type_name);
  EXPECT_NE(realloc_normal, nullptr);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(realloc_normal),
            normal_root.get());
  PartitionRoot::FreeInUnknownRoot(realloc_normal);

  void* recycled_normal = normal_root->Alloc(kTestAllocSize * 2, type_name);
  EXPECT_EQ(UntagPtr(recycled_normal), UntagPtr(realloc_normal));
  normal_root->Free(recycled_normal);
}

TEST_P(PartitionAllocTest, ReallocDirectMapFromIntendedLeakRoot) {
  PartitionOptions leak_opts = GetCommonPartitionOptions();
  leak_opts.thread_cache = PartitionOptions::kDisabled;
  leak_opts.backup_ref_ptr = PartitionOptions::kDisabled;
  leak_opts.intended_leak = PartitionOptions::kEnabled;
  std::unique_ptr<PartitionRoot> leak_root =
      CreateCustomTestRoot(leak_opts, {});

  PartitionOptions normal_opts = GetCommonPartitionOptions();
  normal_opts.thread_cache = PartitionOptions::kDisabled;
  normal_opts.backup_ref_ptr = PartitionOptions::kDisabled;
  normal_opts.intended_leak = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> normal_root =
      CreateCustomTestRoot(normal_opts, {});

  const size_t kDirectMapSize = BucketIndexLookup::kMaxBucketSize + 1;

  // Shrinking a direct-mapped allocation to a bucketed size moves it.
  void* shrink_ptr = leak_root->Alloc(kDirectMapSize, type_name);
  void* shrunk_ptr =
      normal_root->Realloc(shrink_ptr, kTestAllocSize, type_name);
  EXPECT_NE(shrunk_ptr, nullptr);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(shrunk_ptr), leak_root.get());
  PartitionRoot::FreeInUnknownRoot(shrunk_ptr);

  // Growing a direct-mapped allocation stays in the root whether or not it
  // moves.
  void* grow_ptr = leak_root->Alloc(kDirectMapSize, type_name);
  void* grown_ptr =
      normal_root->Realloc(grow_ptr, kDirectMapSize * 4, type_name);
  EXPECT_NE(grown_ptr, nullptr);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(grown_ptr), leak_root.get());
  PartitionRoot::FreeInUnknownRoot(grown_ptr);
}

TEST_P(PartitionAllocTest, ZapOnFree) {
  void* ptr = allocator.root()->Alloc(1, type_name);
  EXPECT_TRUE(ptr);
  PA_UNSAFE_TODO(memset(ptr, 'A', 1));
  constexpr auto kFlags = FreeFlags::kSchedulerLoopQuarantine;
  allocator.root()->Free<kFlags>(ptr);
  // Accessing memory after free requires a retag.
  ptr = tagging::LoadTagFromMemory(ptr);
  EXPECT_NE('A', *static_cast<unsigned char*>(ptr));

  constexpr size_t size = 1024;
  ptr = allocator.root()->Alloc(size, type_name);
  EXPECT_TRUE(ptr);
  PA_UNSAFE_TODO(memset(ptr, 'A', size));
  allocator.root()->Free<kFlags>(ptr);
  // Accessing memory after free requires a retag.
  ptr = tagging::LoadTagFromMemory(ptr);
  EXPECT_NE('A', *static_cast<unsigned char*>(ptr));
  EXPECT_EQ(kFreedByte, *(PA_UNSAFE_TODO(static_cast<unsigned char*>(ptr) +
                                         2 * sizeof(void*))));
  EXPECT_EQ(kFreedByte,
            *(PA_UNSAFE_TODO(static_cast<unsigned char*>(ptr) + size - 1)));

  // Make sure the quarantine is empty before the root is reset.
  internal::ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch(
      allocator.root());
  branch.Purge();
}

#if PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_ANDROID) || \
    PA_BUILDFLAG(IS_CHROMEOS)

TEST_P(PartitionAllocTest, InaccessibleRegionAfterSlotSpans) {
  // There is inaccessible space only when this setting is not enabled,
  // otherwise we extend the region to use fewer memory regions.
  if (kUseFewerMemoryRegions) {
    GTEST_SKIP();
  }

  auto* root = allocator.root();
  // Look for an allocation size that matches a bucket which doesn't fill its
  // last PartitionPage.  Scan through allocation sizes rather than buckets_, as
  // depending on the bucket distribution, some buckets_ may not be active.
  PartitionBucket* incomplete_bucket = nullptr;
  // Only regular buckets_, give up if we can't find one (and GTEST_SKIP()
  // below).
  for (size_t alloc_size = 0;
       alloc_size < MaxRegularSlotSpanSize() - ExtraAllocSize(allocator);
       alloc_size++) {
    size_t index = SizeToIndex(alloc_size + ExtraAllocSize(allocator));
    auto& bucket = PA_UNSAFE_TODO(root->buckets_[index]);
    if (bucket.get_bytes_per_span() != bucket.get_pages_per_slot_span()
                                           << PartitionPageShift()) {
      incomplete_bucket = &bucket;
      break;
    }
  }

  // Didn't find any bucket that doesn't fill the last PartitionPage. Unlikely,
  // but so be it.
  if (!incomplete_bucket) {
    GTEST_SKIP();
  }

  // Allocate memory, get the end of the slot span, and check that there is an
  // inaccessible region starting there.
  void* ptr =
      root->Alloc(incomplete_bucket->slot_size - ExtraAllocSize(allocator), "");
  ASSERT_TRUE(ptr);
  uintptr_t start = SlotSpan::ToSlotSpanStart(
                        SlotSpan::FromAddr(tagging::StripTag(ptr), root), root)
                        .value();
  uintptr_t end = start + incomplete_bucket->get_bytes_per_span();

  std::string proc_maps;
  std::vector<base::debug::MappedMemoryRegion> regions;
  ASSERT_TRUE(base::debug::ReadProcMaps(&proc_maps));
  ASSERT_TRUE(base::debug::ParseProcMaps(proc_maps, &regions));
  bool found = false;
  for (const auto& region : regions) {
    if (region.start == end) {
      found = true;
      EXPECT_EQ(region.permissions, base::debug::MappedMemoryRegion::PRIVATE);
      break;
    }
  }
  EXPECT_TRUE(found);

  root->Free(ptr);
}

TEST_P(PartitionAllocTest, FewerMemoryRegions) {
  static_assert(kUseFewerMemoryRegions);
  auto* root = allocator.root();

  // Look for an allocation size that matches a bucket which doesn't fill its
  // last PartitionPage.  Scan through allocation sizes rather than buckets_, as
  // depending on the bucket distribution, some buckets_ may not be active.
  PartitionBucket* incomplete_bucket = nullptr;
  // Only regular buckets_, give up if we can't find one (and GTEST_SKIP()
  // below).
  for (size_t alloc_size = 0;
       alloc_size < MaxRegularSlotSpanSize() - ExtraAllocSize(allocator);
       alloc_size++) {
    size_t index = SizeToIndex(alloc_size + ExtraAllocSize(allocator));
    auto& bucket = PA_UNSAFE_TODO(root->buckets_[index]);
    if (bucket.get_bytes_per_span() != bucket.get_pages_per_slot_span()
                                           << PartitionPageShift()) {
      incomplete_bucket = &bucket;
      break;
    }
  }

  // Didn't find any bucket that doesn't fill the last PartitionPage. Unlikely,
  // but so be it.
  if (!incomplete_bucket) {
    GTEST_SKIP();
  }

  // Allocate memory, get the end of the slot span, and check that there is an
  // inaccessible region starting there.
  void* ptr =
      root->Alloc(incomplete_bucket->slot_size - ExtraAllocSize(allocator), "");
  ASSERT_TRUE(ptr);
  uintptr_t start = SlotSpan::ToSlotSpanStart(
                        SlotSpan::FromAddr(tagging::StripTag(ptr), root), root)
                        .value();
  uintptr_t end = start + incomplete_bucket->get_bytes_per_span();

  std::string proc_maps;
  std::vector<base::debug::MappedMemoryRegion> regions;
  ASSERT_TRUE(base::debug::ReadProcMaps(&proc_maps));
  ASSERT_TRUE(base::debug::ParseProcMaps(proc_maps, &regions));

  // Cannot find a region that starts exactly at the end of the incomplete slot
  // span.
  bool found = false;
  for (const auto& region : regions) {
    if (region.start == end) {
      found = true;
      break;
    }
  }
  EXPECT_FALSE(found);

  // The enclosing region has RW permissions.
  found = false;
  for (const auto& region : regions) {
    if (region.start <= end && region.end >= end) {
      EXPECT_EQ(region.permissions,
                base::debug::MappedMemoryRegion::READ |
                    base::debug::MappedMemoryRegion::WRITE |
                    base::debug::MappedMemoryRegion::PRIVATE);
      found = true;
      break;
    }
  }
  EXPECT_TRUE(found);

  root->Free(ptr);
}

#endif  // PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_ANDROID) ||
        // PA_BUILDFLAG(IS_CHROMEOS)

TEST_P(PartitionAllocTest, ZeroFreedMemory) {
  auto* root = allocator.root();
  ASSERT_TRUE(root->settings_.eventually_zero_freed_memory);

  constexpr int kByte = 'A';
  auto alloc_and_return_freed_pointer = [&](size_t size) {
    void* ptr = allocator.root()->Alloc(size, type_name);
    EXPECT_TRUE(ptr);
    PA_UNSAFE_TODO(memset(ptr, kByte, size));
    allocator.root()->Free(ptr);
    // Accessing memory after free requires a retag.
    ptr = tagging::LoadTagFromMemory(ptr);
    // Freed memory is always different at its first byte, because of the
    // freelist.
    EXPECT_NE(kByte, *static_cast<unsigned char*>(ptr));
    return ptr;
  };

  // Zeroing of regular allocations.
  size_t size = 1024;
  void* ptr = alloc_and_return_freed_pointer(size);
  EXPECT_EQ(0, *(PA_UNSAFE_TODO(static_cast<unsigned char*>(ptr) +
                                2 * sizeof(void*))));
  EXPECT_EQ(0, *(PA_UNSAFE_TODO(static_cast<unsigned char*>(ptr) + size - 1)));

  // Single-slot slot span are not zeroed.
  size = MaxRegularSlotSpanSize() + 1;
  ptr = alloc_and_return_freed_pointer(size);
  // Not asserting on the specific value because depending on flags, the memory
  // may be zapped anyway.
  EXPECT_NE(0, *(PA_UNSAFE_TODO(static_cast<unsigned char*>(ptr) +
                                2 * sizeof(void*))));
  EXPECT_NE(0, *(PA_UNSAFE_TODO(static_cast<unsigned char*>(ptr) + size - 1)));

  // No test with direct-mapped allocations, as they are decommitted right away,
  // and the freed memory cannot be touched anymore.
}

TEST_P(PartitionAllocTest, Bug_897585) {
  // Need sizes big enough to be direct mapped and a delta small enough to
  // allow reuse of the slot span when cookied. These numbers fall out of the
  // test case in the indicated bug.
  size_t kInitialSize = 983050;
  size_t kDesiredSize = 983100;
  ASSERT_GT(kInitialSize, BucketIndexLookup::kMaxBucketSize);
  ASSERT_GT(kDesiredSize, BucketIndexLookup::kMaxBucketSize);
  void* ptr = allocator.root()->Alloc<AllocFlags::kReturnNull>(kInitialSize);
  ASSERT_NE(nullptr, ptr);
  ptr = allocator.root()->Realloc<AllocFlags::kReturnNull>(ptr, kDesiredSize,
                                                           nullptr);
  ASSERT_NE(nullptr, ptr);
  PA_UNSAFE_TODO(memset(ptr, 0xbd, kDesiredSize));
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, OverrideHooks) {
  constexpr size_t kOverriddenSize = 1234;
  constexpr const char* kOverriddenType = "Overridden type";
  constexpr unsigned char kOverriddenChar = 'A';

  // Marked static so that we can use them in non-capturing lambdas below.
  // (Non-capturing lambdas convert directly to function pointers.)
  static volatile bool free_called = false;
  static void* overridden_allocation = nullptr;
  overridden_allocation = malloc(kOverriddenSize);
  PA_UNSAFE_TODO(
      memset(overridden_allocation, kOverriddenChar, kOverriddenSize));

  PartitionAllocHooks::SetOverrideHooks(
      [](void** out, AllocFlags flags, size_t size, const char* type_name,
         std::optional<size_t> alignment, bool use_brp) -> bool {
        if (size == kOverriddenSize && type_name == kOverriddenType) {
          *out = overridden_allocation;
          return true;
        }
        return false;
      },
      [](void* address, FreeFlags flags) -> bool {
        if (address == overridden_allocation) {
          free_called = true;
          return true;
        }
        return false;
      },
      [](size_t* out, void* address) -> bool {
        if (address == overridden_allocation) {
          *out = kOverriddenSize;
          return true;
        }
        return false;
      });

  void* ptr = allocator.root()->Alloc<AllocFlags::kReturnNull>(kOverriddenSize,
                                                               kOverriddenType);
  ASSERT_EQ(ptr, overridden_allocation);

  allocator.root()->Free(ptr);
  EXPECT_TRUE(free_called);

  // overridden_allocation has not actually been freed so we can now immediately
  // realloc it.
  free_called = false;
  ptr = allocator.root()->Realloc<AllocFlags::kReturnNull>(ptr, 1, nullptr);
  ASSERT_NE(ptr, nullptr);
  EXPECT_NE(ptr, overridden_allocation);
  EXPECT_TRUE(free_called);
  EXPECT_EQ(*(char*)ptr, kOverriddenChar);
  allocator.root()->Free(ptr);

  PartitionAllocHooks::SetOverrideHooks(nullptr, nullptr, nullptr);
  free(overridden_allocation);
}

TEST_P(PartitionAllocTest, Alignment) {
  std::vector<void*> allocated_ptrs;

  for (size_t size = 1; size <= PartitionPageSize(); size <<= 1) {
    if (size <= ExtraAllocSize(allocator)) {
      continue;
    }
    size_t requested_size = size - ExtraAllocSize(allocator);

    // All allocations which are not direct-mapped occupy contiguous slots of a
    // span, starting on a page boundary. This means that allocations are first
    // rounded up to the nearest bucket size, then have an address of the form:
    //   (partition-page-aligned address) + i * bucket_size.
    //
    // All powers of two are bucket sizes, meaning that all power of two
    // allocations smaller than a page will be aligned on the allocation size.
    size_t expected_alignment = size;
    for (int index = 0; index < 3; index++) {
      void* ptr = allocator.root()->Alloc(requested_size);
      allocated_ptrs.push_back(ptr);
      EXPECT_EQ(
          0u, SlotStart::Unchecked(ptr).StripTag().value() % expected_alignment)
          << (index + 1) << "-th allocation of size=" << size;
    }
  }

  for (void* ptr : allocated_ptrs) {
    allocator.root()->Free(ptr);
  }
}

TEST_P(PartitionAllocTest, FundamentalAlignment) {
  // See the test above for details. Essentially, checking the bucket size is
  // sufficient to ensure that alignment will always be respected, as long as
  // the fundamental alignment is <= 16 bytes.
  size_t fundamental_alignment = kAlignment;
  for (size_t size = 0; size < SystemPageSize(); size++) {
    // Allocate several pointers, as the first one in use in a size class will
    // be aligned on a page boundary.
    void* ptr = allocator.root()->Alloc(size);
    void* ptr2 = allocator.root()->Alloc(size);
    void* ptr3 = allocator.root()->Alloc(size);

    EXPECT_EQ(UntagPtr(ptr) % fundamental_alignment, 0u);
    EXPECT_EQ(UntagPtr(ptr2) % fundamental_alignment, 0u);
    EXPECT_EQ(UntagPtr(ptr3) % fundamental_alignment, 0u);

    uintptr_t slot_start = SlotStart::Unchecked(ptr).StripTag().value();
    // The capacity(C) is slot size - ExtraAllocSize(allocator).
    // Since slot size is multiples of kAlignment,
    // C % kAlignment == (slot_size - ExtraAllocSize(allocator)) % kAlignment.
    // C % kAlignment == (-ExtraAllocSize(allocator)) % kAlignment.
    EXPECT_EQ(allocator.root()->AllocationCapacityFromSlotStart(
                  UntaggedSlotStart::Unchecked(slot_start)) %
                  fundamental_alignment,
              -ExtraAllocSize(allocator) % fundamental_alignment);

    allocator.root()->Free(ptr);
    allocator.root()->Free(ptr2);
    allocator.root()->Free(ptr3);
  }
}

void VerifyAlignment(PartitionRoot* root,
                     size_t size,
                     size_t alignment,
                     FreeFunction free_func) {
  std::vector<void*> allocated_ptrs;

  for (int index = 0; index < 3; index++) {
    void* ptr = root->AlignedAlloc(alignment, size);
    ASSERT_TRUE(ptr);
    allocated_ptrs.push_back(ptr);
    EXPECT_EQ(0ull, UntagPtr(ptr) % alignment)
        << (index + 1) << "-th allocation of size=" << size
        << ", alignment=" << alignment;
  }

  for (void* ptr : allocated_ptrs) {
    free_func(root, ptr, size, alignment);
  }
}

TEST_P(PartitionAllocWithFreeWithSizeAndAlignmentTest, AlignedAlloc) {
  size_t alloc_sizes[] = {1,
                          10,
                          100,
                          1000,
                          10000,
                          60000,
                          70000,
                          130000,
                          500000,
                          900000,
                          BucketIndexLookup::kMaxBucketSize + 1,
                          2 * BucketIndexLookup::kMaxBucketSize,
                          kSuperPageSize - 2 * PartitionPageSize(),
                          4 * BucketIndexLookup::kMaxBucketSize};
  for (size_t alloc_size : alloc_sizes) {
    for (size_t alignment = 1; alignment <= kMaxSupportedAlignment;
         alignment <<= 1) {
      VerifyAlignment(allocator.root(), alloc_size, alignment,
                      GetParam().free_func);
    }
  }
}

TEST_P(PartitionAllocWithFreeWithSizeAndAlignmentTest,
       AlignedAllocPowerOfTwoDoesNotAllocate2PageSize) {
  // Test power-of-two requested sizes with alignments <= PartitionPageSize().
  const struct {
    size_t requested_size;
    size_t alignment;
  } kTestCases[] = {
      {512, 64}, {512, 128}, {1024, 64}, {1024, 256}, {2048, 128}, {4096, 512},
  };

  for (const auto& test_case : kTestCases) {
    // Allocate multiple pointers to ensure that subsequent slots in the slot
    // span (at non-zero slot offsets) also guarantee alignment.
    std::vector<void*> allocated_ptrs;
    for (int i = 0; i < 3; ++i) {
      void* ptr = allocator.root()->AlignedAlloc(test_case.alignment,
                                                 test_case.requested_size);
      ASSERT_TRUE(ptr);
      allocated_ptrs.push_back(ptr);

      // 1. Verify strict pointer alignment.
      EXPECT_EQ(0u, UntagPtr(ptr) & (test_case.alignment - 1))
          << i << "-th allocation of size=" << test_case.requested_size
          << ", alignment=" << test_case.alignment;

      // 2. Verify that the assigned bucket slot size is strictly smaller than
      // double the requested size (which was the old power-of-two behavior when
      // extras were added).
      auto* slot_span =
          SlotSpanMetadata::FromObjectInnerPtr(ptr, allocator.root());
      size_t actual_slot_size = slot_span->bucket->slot_size;
      EXPECT_LT(actual_slot_size, test_case.requested_size * 2)
          << "Failed savings check for size=" << test_case.requested_size
          << ", alignment=" << test_case.alignment;

      // 3. Verify exact expected slot size based on AlignUp.
      size_t raw_size =
          allocator.root()->AdjustSizeForExtrasAdd(test_case.requested_size);
      size_t aligned_raw_size =
          internal::base::bits::AlignUp(raw_size, test_case.alignment);
      size_t expected_bucket_size = SizeToBucketSize(aligned_raw_size);
      EXPECT_EQ(expected_bucket_size, actual_slot_size);
    }

    // 4. Verify clean deallocation (tests both standard Free and Free with
    // size/alignment hints via test parameterization).
    for (void* ptr : allocated_ptrs) {
      GetParam().free_func(allocator.root(), ptr, test_case.requested_size,
                           test_case.alignment);
    }
  }
}

// Test that the optimized `GetSlotNumber` implementation produces valid
// results.
TEST_P(PartitionAllocTest, OptimizedGetSlotNumber) {
  for (size_t i = 0; i < BucketIndexLookup::kNumBuckets; ++i) {
    auto& bucket = PA_UNSAFE_TODO(allocator.root()->buckets_[i]);
    if (SizeToIndex(bucket.slot_size) != i) {
      continue;
    }
    for (size_t slot = 0, offset = 0; slot < bucket.get_slots_per_span();
         ++slot, offset += bucket.slot_size) {
      EXPECT_EQ(slot, bucket.GetSlotNumber(offset));
      EXPECT_EQ(slot, bucket.GetSlotNumber(offset + bucket.slot_size / 2));
      EXPECT_EQ(slot, bucket.GetSlotNumber(offset + bucket.slot_size - 1));
    }
  }
}

TEST_P(PartitionAllocTest, GetExternalUsableSizeNull) {
  EXPECT_EQ(0ULL, PartitionRoot::GetExternalUsableSize(nullptr));
}

TEST_P(PartitionAllocTest, GetExternalUsableSize) {
  size_t delta = 31;
  for (size_t size = 1; size <= kMinDirectMappedDownsize; size += delta) {
    void* ptr = allocator.root()->Alloc(size);
    EXPECT_TRUE(ptr);
    size_t usable_size = PartitionRoot::GetExternalUsableSize(ptr);
    EXPECT_LE(size, usable_size);
    PA_UNSAFE_TODO(memset(ptr, 0xDE, usable_size));
    // Should not crash when free the ptr.
    allocator.root()->Free(ptr);
  }
}

TEST_P(PartitionAllocTest, Bookkeeping) {
  auto& root = *allocator.root();

  EXPECT_EQ(0U, root.total_size_of_committed_pages_);
  EXPECT_EQ(0U, root.max_size_of_committed_pages_);
  EXPECT_EQ(0U, root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(0U, root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(0U, root.total_size_of_super_pages_);
  size_t small_size = 1000;

  // A full slot span of size 1 partition page is committed.
  void* ptr = root.Alloc(small_size - ExtraAllocSize(allocator), type_name);
  // Lazy commit commits only needed pages.
  size_t expected_committed_size =
      kUseLazyCommit ? SystemPageSize() : PartitionPageSize();
  size_t expected_super_pages_size = kSuperPageSize;
  size_t expected_max_committed_size = expected_committed_size;
  size_t bucket_index = SizeToIndex(small_size - ExtraAllocSize(allocator));
  PartitionBucket* bucket = PA_UNSAFE_TODO(&root.buckets_[bucket_index]);
  size_t expected_total_allocated_size = bucket->slot_size;
  size_t expected_max_allocated_size = expected_total_allocated_size;

  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Freeing memory doesn't result in decommitting pages right away.
  root.Free(ptr);
  expected_total_allocated_size = 0U;
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Allocating the same size lands it in the same slot span.
  ptr = root.Alloc(small_size - ExtraAllocSize(allocator), type_name);
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Freeing memory doesn't result in decommitting pages right away.
  root.Free(ptr);
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Allocating another size commits another slot span.
  ptr = root.Alloc(2 * small_size - ExtraAllocSize(allocator), type_name);
  expected_committed_size +=
      kUseLazyCommit ? SystemPageSize() : PartitionPageSize();
  expected_max_committed_size =
      std::max(expected_max_committed_size, expected_committed_size);
  expected_max_allocated_size =
      std::max(expected_max_allocated_size, static_cast<size_t>(2048));
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Freeing memory doesn't result in decommitting pages right away.
  root.Free(ptr);
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Single-slot slot spans...
  //
  // When the system page size is larger than 4KiB, we don't necessarily have
  // enough space in the superpage to store two of the largest bucketed
  // allocations, particularly when we reserve extra space for e.g. bitmaps.
  // To avoid this, we use something just below
  // BucketIndexLookup::kMaxBucketSize.
  size_t big_size =
      BucketIndexLookup::kMaxBucketSize * 4 / 5 - SystemPageSize();

  ASSERT_GT(big_size, MaxRegularSlotSpanSize());
  ASSERT_LE(big_size, BucketIndexLookup::kMaxBucketSize);
  bucket_index = SizeToIndex(big_size - ExtraAllocSize(allocator));
  bucket = PA_UNSAFE_TODO(&root.buckets_[bucket_index]);
  // Assert the allocation doesn't fill the entire span nor entire partition
  // page, to make the test more interesting.
  ASSERT_LT(big_size, bucket->get_bytes_per_span());
  ASSERT_NE(big_size % PartitionPageSize(), 0U);
  ptr = root.Alloc(big_size - ExtraAllocSize(allocator), type_name);
  expected_committed_size += bucket->get_bytes_per_span();
  expected_max_committed_size =
      std::max(expected_max_committed_size, expected_committed_size);
  expected_total_allocated_size += bucket->get_bytes_per_span();
  expected_max_allocated_size =
      std::max(expected_max_allocated_size, expected_total_allocated_size);
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Allocating 2nd time doesn't overflow the super page...
  void* ptr2 = root.Alloc(big_size - ExtraAllocSize(allocator), type_name);
  expected_committed_size += bucket->get_bytes_per_span();
  expected_max_committed_size =
      std::max(expected_max_committed_size, expected_committed_size);
  expected_total_allocated_size += bucket->get_bytes_per_span();
  expected_max_allocated_size =
      std::max(expected_max_allocated_size, expected_total_allocated_size);
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // ... but 3rd time does.
  void* ptr3 = root.Alloc(big_size - ExtraAllocSize(allocator), type_name);
  expected_committed_size += bucket->get_bytes_per_span();
  expected_max_committed_size =
      std::max(expected_max_committed_size, expected_committed_size);
  expected_total_allocated_size += bucket->get_bytes_per_span();
  expected_max_allocated_size =
      std::max(expected_max_allocated_size, expected_total_allocated_size);
  expected_super_pages_size += kSuperPageSize;
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Freeing memory doesn't result in decommitting pages right away.
  root.Free(ptr);
  root.Free(ptr2);
  root.Free(ptr3);
  expected_total_allocated_size -= 3 * bucket->get_bytes_per_span();
  expected_max_allocated_size =
      std::max(expected_max_allocated_size, expected_total_allocated_size);
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // Now everything should be decommitted. The reserved space for super pages
  // stays the same and will never go away (by design).
  root.PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
  expected_committed_size = 0;
  EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
  EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
  EXPECT_EQ(expected_total_allocated_size,
            root.get_total_size_of_allocated_bytes());
  EXPECT_EQ(expected_max_allocated_size,
            root.get_max_size_of_allocated_bytes());
  EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);

  // None of the above should affect the direct map space.
  EXPECT_EQ(0U, root.total_size_of_direct_mapped_pages_);

  size_t huge_sizes[] = {
      BucketIndexLookup::kMaxBucketSize + SystemPageSize(),
      BucketIndexLookup::kMaxBucketSize + SystemPageSize() + 123,
      kSuperPageSize - PageAllocationGranularity(),
      kSuperPageSize - SystemPageSize() - PartitionPageSize(),
      kSuperPageSize - PartitionPageSize(),
      kSuperPageSize - SystemPageSize(),
      kSuperPageSize,
      kSuperPageSize + SystemPageSize(),
      kSuperPageSize + PartitionPageSize(),
      kSuperPageSize + SystemPageSize() + PartitionPageSize(),
      kSuperPageSize + PageAllocationGranularity(),
      kSuperPageSize + DirectMapAllocationGranularity(),
  };
  size_t alignments[] = {
      PartitionPageSize(),
      2 * PartitionPageSize(),
      kMaxSupportedAlignment / 2,
      kMaxSupportedAlignment,
  };
  for (size_t huge_size : huge_sizes) {
    ASSERT_GT(huge_size, BucketIndexLookup::kMaxBucketSize);
    for (size_t alignment : alignments) {
      // For direct map, we commit only as many pages as needed.
      size_t aligned_size = partition_alloc::internal::base::bits::AlignUp(
          huge_size, SystemPageSize());
      ptr = root.AllocInternalForTesting(huge_size - ExtraAllocSize(allocator),
                                         alignment, type_name);
      expected_committed_size += aligned_size;
      expected_max_committed_size =
          std::max(expected_max_committed_size, expected_committed_size);
      expected_total_allocated_size += aligned_size;
      expected_max_allocated_size =
          std::max(expected_max_allocated_size, expected_total_allocated_size);
      // The total reserved map includes metadata and guard pages at the ends.
      // It also includes alignment. However, these would double count the first
      // partition page, so it needs to be subtracted.
      size_t surrounding_pages_size =
          PartitionRoot::GetDirectMapMetadataAndGuardPagesSize() + alignment -
          PartitionPageSize();
      size_t expected_direct_map_size =
          partition_alloc::internal::base::bits::AlignUp(
              aligned_size + surrounding_pages_size,
              DirectMapAllocationGranularity());
      EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
      EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
      EXPECT_EQ(expected_total_allocated_size,
                root.get_total_size_of_allocated_bytes());
      EXPECT_EQ(expected_max_allocated_size,
                root.get_max_size_of_allocated_bytes());
      EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);
      EXPECT_EQ(expected_direct_map_size,
                root.total_size_of_direct_mapped_pages_);

      // Freeing memory in the diret map decommits pages right away. The address
      // space is released for reuse too.
      root.Free(ptr);
      expected_committed_size -= aligned_size;
      expected_direct_map_size = 0;
      expected_max_committed_size =
          std::max(expected_max_committed_size, expected_committed_size);
      expected_total_allocated_size -= aligned_size;
      expected_max_allocated_size =
          std::max(expected_max_allocated_size, expected_total_allocated_size);
      EXPECT_EQ(expected_committed_size, root.total_size_of_committed_pages_);
      EXPECT_EQ(expected_max_committed_size, root.max_size_of_committed_pages_);
      EXPECT_EQ(expected_total_allocated_size,
                root.get_total_size_of_allocated_bytes());
      EXPECT_EQ(expected_max_allocated_size,
                root.get_max_size_of_allocated_bytes());
      EXPECT_EQ(expected_super_pages_size, root.total_size_of_super_pages_);
      EXPECT_EQ(expected_direct_map_size,
                root.total_size_of_direct_mapped_pages_);
    }
  }
}

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

TEST_P(PartitionAllocTest, RefCountBasic) {
  if (!UseBRPPool()) {
    return;
  }

  constexpr uint64_t kCookie = 0x1234567890ABCDEF;
  constexpr uint64_t kQuarantined = 0xEFEFEFEFEFEFEFEF;

  size_t alloc_size = 64 - ExtraAllocSize(allocator);
  uint64_t* ptr1 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  EXPECT_TRUE(ptr1);

  *ptr1 = kCookie;

  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr1);
  EXPECT_TRUE(in_slot_metadata->IsAliveWithNoKnownRefs());

  in_slot_metadata->Acquire();
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_TRUE(in_slot_metadata->IsAliveWithNoKnownRefs());
  EXPECT_EQ(*ptr1, kCookie);

  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_FALSE(in_slot_metadata->IsAliveWithNoKnownRefs());

  allocator.root()->Free(ptr1);
  // The allocation shouldn't be reclaimed, and its contents should be zapped.
  // Retag ptr1 to get its correct MTE tag.
  ptr1 = tagging::LoadTagFromMemory(ptr1);
  EXPECT_NE(*ptr1, kCookie);
  EXPECT_EQ(*ptr1, kQuarantined);

  // The allocator should not reuse the original slot since its reference count
  // doesn't equal zero.
  uint64_t* ptr2 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  PA_EXPECT_PTR_NE(ptr1, ptr2);
  allocator.root()->Free(ptr2);

  // When the last reference is released, the slot should become reusable.
  // Retag in_slot_metadata because PartitionAlloc retags ptr to enforce
  // quarantine.
  in_slot_metadata = tagging::LoadTagFromMemory(in_slot_metadata);
  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr1));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
  uint64_t* ptr3 =
      static_cast<uint64_t*>(allocator.root()->Alloc(alloc_size, type_name));
  PA_EXPECT_PTR_EQ(ptr1, ptr3);
  allocator.root()->Free(ptr3);
}

TEST_P(PartitionAllocTest, MaxRefCount) {
  if (!UseBRPPool()) {
    return;
  }

  InSlotMetadata::ResetMaxRefCountForTesting();
  EXPECT_EQ(InSlotMetadata::GetMaxRefCountForReporting(), 0u);

  size_t alloc_size = 64 - ExtraAllocSize(allocator);
  void* ptr = allocator.root()->Alloc(alloc_size, type_name);
  ASSERT_TRUE(ptr);

  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  // Below 2^12 (4096), max_ref_count_ is not updated.
  for (size_t i = 0; i < 4095; ++i) {
    in_slot_metadata->Acquire();
  }
  EXPECT_EQ(InSlotMetadata::GetMaxRefCountForReporting(), 0u);

  // Reaching 4096 (2^12) records 4096.
  in_slot_metadata->Acquire();
  EXPECT_EQ(InSlotMetadata::GetMaxRefCountForReporting(), 4096u);

  // Non-power-of-2 values above 4096 do not update max_ref_count_.
  for (size_t i = 4096; i < 8191; ++i) {
    in_slot_metadata->Acquire();
  }
  EXPECT_EQ(InSlotMetadata::GetMaxRefCountForReporting(), 4096u);

  // Reaching 8192 (2^13) updates max_ref_count_ to 8192.
  in_slot_metadata->Acquire();
  EXPECT_EQ(InSlotMetadata::GetMaxRefCountForReporting(), 8192u);

  for (size_t i = 0; i < 8192; ++i) {
    EXPECT_FALSE(in_slot_metadata->Release());
  }
  // High-water mark should remain 8192 after releases.
  EXPECT_EQ(InSlotMetadata::GetMaxRefCountForReporting(), 8192u);

  allocator.root()->Free(ptr);
}

namespace {

struct ScopedHighRefCountCallbackCleanup {
  ScopedHighRefCountCallbackCleanup() {
    SetHighBrpRefCountDetectedFn(nullptr);
    InSlotMetadata::ResetMaxRefCountForTesting();
  }
  ~ScopedHighRefCountCallbackCleanup() {
    SetHighBrpRefCountDetectedFn(nullptr);
    InSlotMetadata::ResetMaxRefCountForTesting();
  }
};

constexpr InSlotMetadata::CountType PreThresholdPtrCount(uint32_t threshold) {
  return static_cast<InSlotMetadata::CountType>(threshold - 1) *
         InSlotMetadata::kPtrInc;
}

}  // namespace

TEST_P(PartitionAllocTest, HighRefCountCallbackDisabledByNullptr) {
  if (!UseBRPPool()) {
    return;
  }

  ScopedHighRefCountCallbackCleanup cleanup;
  static int call_count = 0;
  call_count = 0;
  auto callback = []() { ++call_count; };

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  constexpr auto kPreThreshold =
      PreThresholdPtrCount(InSlotMetadata::kHighRefCountThreshold);

  // Disabled initially via nullptr.
  SetHighBrpRefCountDetectedFn(nullptr);
  SetRefCountForTesting(in_slot_metadata, kPreThreshold);
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 0);

  // Passing nullptr disarms a previously armed callback.
  SetHighBrpRefCountDetectedFn(callback);
  SetHighBrpRefCountDetectedFn(nullptr);
  SetRefCountForTesting(in_slot_metadata, kPreThreshold);
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 0);

  SetRefCountForTesting(in_slot_metadata, 0);
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, HighRefCountCallbackFiresOnceAtThreshold) {
  if (!UseBRPPool()) {
    return;
  }

  ScopedHighRefCountCallbackCleanup cleanup;
  static int call_count = 0;
  call_count = 0;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  constexpr uint32_t kThreshold = InSlotMetadata::kHighRefCountThreshold;
  SetHighBrpRefCountDetectedFn([]() { ++call_count; });

  // Tracked powers of 2 below `kHighRefCountThreshold` do not fire.
  SetRefCountForTesting(in_slot_metadata, PreThresholdPtrCount(kThreshold / 2));
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 0);

  // Reaching `kHighRefCountThreshold` fires once.
  SetRefCountForTesting(in_slot_metadata, PreThresholdPtrCount(kThreshold));
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 1);

  // Reaching the next power of 2 does not fire a second time (one-shot).
  SetRefCountForTesting(in_slot_metadata, PreThresholdPtrCount(kThreshold * 2));
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 1);

  SetRefCountForTesting(in_slot_metadata, 0);
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, HighRefCountCallbackUnprotectedPtr) {
  if (!UseBRPPool()) {
    return;
  }

  ScopedHighRefCountCallbackCleanup cleanup;
  static int call_count = 0;
  call_count = 0;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  constexpr uint32_t kThreshold = InSlotMetadata::kHighRefCountThreshold;
  SetHighBrpRefCountDetectedFn([]() { ++call_count; });

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  SetUnprotectedRefCountForTesting(
      in_slot_metadata, static_cast<InSlotMetadata::CountType>(kThreshold - 1) *
                            InSlotMetadata::kUnprotectedPtrInc);
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(call_count, 1);
  SetUnprotectedRefCountForTesting(in_slot_metadata, 0);
#else
  SetRefCountForTesting(in_slot_metadata, PreThresholdPtrCount(kThreshold));
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(call_count, 1);
  SetRefCountForTesting(in_slot_metadata, 0);
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, HighRefCountCallbackReentrant) {
  if (!UseBRPPool()) {
    return;
  }

  ScopedHighRefCountCallbackCleanup cleanup;
  static int call_count = 0;
  static InSlotMetadata* reentrant_metadata = nullptr;
  call_count = 0;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  reentrant_metadata = in_slot_metadata;

  constexpr uint32_t kThreshold = InSlotMetadata::kHighRefCountThreshold;
  SetHighBrpRefCountDetectedFn([]() {
    ++call_count;
    if (call_count == 1) {
      PartitionAllocTest::SetRefCountForTesting(
          reentrant_metadata,
          PreThresholdPtrCount(InSlotMetadata::kHighRefCountThreshold * 2));
      reentrant_metadata->Acquire();
      SetHighBrpRefCountDetectedFn(nullptr);
    }
  });

  SetRefCountForTesting(in_slot_metadata, PreThresholdPtrCount(kThreshold));
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 1);

  reentrant_metadata = nullptr;
  SetRefCountForTesting(in_slot_metadata, 0);
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, HighRefCountCallbackMaxTrackedPowerOf2) {
  if (!UseBRPPool()) {
    return;
  }

  ScopedHighRefCountCallbackCleanup cleanup;
  static int call_count = 0;
  call_count = 0;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  constexpr uint32_t kMaxTrackedPowerOf2 = static_cast<uint32_t>(
      std::bit_floor(InSlotMetadata::kMaxPtrCount >>
                     std::countr_zero(InSlotMetadata::kPtrCountMask)));
  SetHighBrpRefCountDetectedFn([]() { ++call_count; });
  SetRefCountForTesting(in_slot_metadata,
                        PreThresholdPtrCount(kMaxTrackedPowerOf2));
  in_slot_metadata->Acquire();
  EXPECT_EQ(call_count, 1);

  SetRefCountForTesting(in_slot_metadata, 0);
  allocator.root()->Free(ptr);
}

TEST_P(PartitionAllocTest, HighRefCountCallbackConcurrent) {
  if (!UseBRPPool()) {
    return;
  }

  ScopedHighRefCountCallbackCleanup cleanup;
  static std::atomic<int> call_count{0};
  auto callback = []() { call_count.fetch_add(1, std::memory_order_relaxed); };

  constexpr auto kPreThreshold =
      PreThresholdPtrCount(InSlotMetadata::kHighRefCountThreshold);
  constexpr size_t kNumThreads = 4;
  constexpr int kNumRounds = 16;

  const size_t alloc_size = 64 - ExtraAllocSize(allocator);
  std::array<void*, kNumThreads> ptrs{};
  std::array<InSlotMetadata*, kNumThreads> metadatas{};
  for (size_t i = 0; i < kNumThreads; ++i) {
    ptrs[i] = allocator.root()->Alloc(alloc_size, type_name);
    ASSERT_TRUE(ptrs[i]);
    metadatas[i] =
        allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptrs[i]);
  }

  struct HighRefCountWorker : public base::PlatformThreadForTesting::Delegate {
    HighRefCountWorker(InSlotMetadata* metadata,
                       std::atomic<int>& current_round,
                       std::atomic<size_t>& done_count,
                       std::atomic<bool>& abort,
                       int num_rounds)
        : metadata_(metadata),
          current_round_(current_round),
          done_count_(done_count),
          abort_(abort),
          num_rounds_(num_rounds) {}

    void ThreadMain() override {
      for (int round = 0; round < num_rounds_; ++round) {
        while (current_round_.load(std::memory_order_acquire) < round) {
          if (abort_.load(std::memory_order_acquire)) {
            return;
          }
          base::PlatformThreadForTesting::YieldCurrentThread();
        }
        metadata_->Acquire();
        done_count_.fetch_add(1, std::memory_order_release);
      }
    }

    InSlotMetadata* const metadata_;
    std::atomic<int>& current_round_;
    std::atomic<size_t>& done_count_;
    std::atomic<bool>& abort_;
    const int num_rounds_;
  };

  std::atomic<int> current_round{-1};
  std::atomic<size_t> done_count{0};
  std::atomic<bool> abort{false};

  std::vector<std::unique_ptr<HighRefCountWorker>> workers;
  workers.reserve(kNumThreads);
  for (size_t i = 0; i < kNumThreads; ++i) {
    workers.push_back(std::make_unique<HighRefCountWorker>(
        metadatas[i], current_round, done_count, abort, kNumRounds));
  }

  std::array<base::PlatformThreadHandle, kNumThreads> handles{};
  size_t created_threads = 0;
  for (size_t i = 0; i < kNumThreads; ++i) {
    if (!base::PlatformThreadForTesting::Create(0, workers[i].get(),
                                                &handles[i])) {
      break;
    }
    ++created_threads;
  }

  if (created_threads < kNumThreads) {
    abort.store(true, std::memory_order_release);
    for (size_t i = 0; i < created_threads; ++i) {
      base::PlatformThreadForTesting::Join(handles[i]);
    }
    for (size_t i = 0; i < kNumThreads; ++i) {
      SetRefCountForTesting(metadatas[i], 0);
      allocator.root()->Free(ptrs[i]);
    }
    FAIL() << "Failed to create worker threads";
  }

  for (int round = 0; round < kNumRounds; ++round) {
    call_count.store(0, std::memory_order_relaxed);
    done_count.store(0, std::memory_order_relaxed);
    for (size_t i = 0; i < kNumThreads; ++i) {
      SetRefCountForTesting(metadatas[i], kPreThreshold);
    }
    SetHighBrpRefCountDetectedFn(callback);
    current_round.store(round, std::memory_order_release);

    while (done_count.load(std::memory_order_acquire) < kNumThreads) {
      base::PlatformThreadForTesting::YieldCurrentThread();
    }

    EXPECT_EQ(call_count.load(std::memory_order_relaxed), 1);
  }

  for (auto& handle : handles) {
    base::PlatformThreadForTesting::Join(handle);
  }
  for (size_t i = 0; i < kNumThreads; ++i) {
    SetRefCountForTesting(metadatas[i], 0);
    allocator.root()->Free(ptrs[i]);
  }
}

void PartitionAllocTest::RunRefCountReallocSubtest(size_t orig_size,
                                                   size_t new_size) {
  void* ptr1 = allocator.root()->Alloc(orig_size, type_name);
  EXPECT_TRUE(ptr1);

  auto* in_slot_metadata1 =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr1);
  EXPECT_TRUE(in_slot_metadata1->IsAliveWithNoKnownRefs());

  in_slot_metadata1->AcquireFromUnprotectedPtr();
  EXPECT_FALSE(in_slot_metadata1->IsAliveWithNoKnownRefs());

  void* ptr2 = allocator.root()->Realloc(ptr1, new_size, type_name);
  EXPECT_TRUE(ptr2);

  // PartitionAlloc may retag memory areas on realloc (even if they
  // do not move), so recover the true tag here.
  in_slot_metadata1 = tagging::LoadTagFromMemory(in_slot_metadata1);

  // Re-query in-slot metadata. It may have moved if Realloc changed the slot.
  auto* in_slot_metadata2 =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr2);

  if (UntagPtr(ptr1) == UntagPtr(ptr2)) {
    // If the slot didn't change, in-slot metadata should stay the same.
    EXPECT_EQ(in_slot_metadata1, in_slot_metadata2);
    EXPECT_FALSE(in_slot_metadata2->IsAliveWithNoKnownRefs());

    EXPECT_FALSE(in_slot_metadata2->ReleaseFromUnprotectedPtr());
  } else {
    // If the allocation was moved to another slot, the old in-slot metadata
    // stayed in the same location in memory, is no longer alive, but still has
    // a reference. The new in-slot metadata is alive, but has no references.
    EXPECT_NE(in_slot_metadata1, in_slot_metadata2);
    EXPECT_FALSE(in_slot_metadata1->IsAlive());
    EXPECT_FALSE(in_slot_metadata1->IsAliveWithNoKnownRefs());
    EXPECT_TRUE(in_slot_metadata2->IsAliveWithNoKnownRefs());

    EXPECT_TRUE(in_slot_metadata1->ReleaseFromUnprotectedPtr());

    auto slot_info = partition_alloc::SlotAddressAndSize::FromBRPPool(
        tagging::StripTag(ptr1));
    QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
  }

  allocator.root()->Free(ptr2);
}

TEST_P(PartitionAllocTest, RefCountRealloc) {
  if (!UseBRPPool()) {
    return;
  }

  size_t raw_sizes[] = {500, 5000, 50000, 400000, 5000000};

  for (size_t raw_size : raw_sizes) {
    size_t alloc_size = raw_size - ExtraAllocSize(allocator);
    RunRefCountReallocSubtest(alloc_size, alloc_size - 9);
    RunRefCountReallocSubtest(alloc_size, alloc_size + 9);
    RunRefCountReallocSubtest(alloc_size, alloc_size * 2);
    RunRefCountReallocSubtest(alloc_size, alloc_size / 2);
    RunRefCountReallocSubtest(alloc_size, alloc_size / 10 * 11);
    RunRefCountReallocSubtest(alloc_size, alloc_size / 10 * 9);
  }
}

TEST_P(PartitionAllocTest, ExtraExtrasSize) {
  constexpr size_t kExtraExtrasSize = 4;
  constexpr size_t kSlotSize = 64;

  std::unique_ptr<PartitionRoot> root_with_extra = CreateCustomTestRoot(
      [&]() {
        PartitionOptions opts = GetCommonPartitionOptions();
        opts.backup_ref_ptr = PartitionOptions::kEnabled;
        opts.backup_ref_ptr_extra_extras_size = kExtraExtrasSize;
        return opts;
      }(),
      {});
  std::unique_ptr<PartitionRoot> root_no_extra = CreateCustomTestRoot(
      [&]() {
        PartitionOptions opts = GetCommonPartitionOptions();
        opts.backup_ref_ptr = PartitionOptions::kEnabled;
        return opts;
      }(),
      {});

  // Max size which fits within 64 bytes bucket when there is no extra.
  const size_t alloc_size =
      root_no_extra->AdjustSizeForExtrasSubtract(kSlotSize);

  EXPECT_EQ(
      root_with_extra->AdjustSizeForExtrasAdd(alloc_size),
      root_no_extra->AdjustSizeForExtrasAdd(alloc_size) + kExtraExtrasSize);

  void* ptr1 = root_with_extra->Alloc(alloc_size, type_name);
  auto* slot_span1 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr1).StripTag(), root_with_extra.get());

  void* ptr2 = root_no_extra->Alloc(alloc_size, type_name);
  auto* slot_span2 = SlotSpan::FromSlotStart(
      SlotStart::Unchecked(ptr2).StripTag(), root_no_extra.get());

  // Verify adding extra consumes more memory.
  EXPECT_NE(slot_span1->bucket->slot_size, slot_span2->bucket->slot_size);

  root_no_extra->Free(ptr2);
}

TEST_P(PartitionAllocTest, ExtraExtrasNullfyOffByOneDetection) {
#if !PA_BUILDFLAG(HAS_64_BIT_POINTERS)
  GTEST_SKIP()
      << "This test is not compatible with 32-bit bucket distribution.";
#else
  std::unique_ptr<PartitionRoot> root_no_extra = CreateCustomTestRoot(
      [&]() {
        PartitionOptions opts = GetCommonPartitionOptions();
        opts.backup_ref_ptr = PartitionOptions::kEnabled;
        return opts;
      }(),
      {});

  // `ptr1` can be located at page start hence lacks in-slot style
  // `InSlotMetadata`. See `InSlotMetadataPointer()`.
  int64_t* ptr1 = static_cast<int64_t*>(root_no_extra->Alloc(8));
  int64_t* ptr2 = static_cast<int64_t*>(root_no_extra->Alloc(8));

  // Off-by-one (8 bytes).
  EXPECT_DEATH_IF_SUPPORTED(
      (PA_UNSAFE_TODO(ptr2[1]) = 0, root_no_extra->Free(ptr2)), "");

  root_no_extra->Free(ptr2);
  root_no_extra->Free(ptr1);

  // Repeat the same but with extra extras of 8 bytes.
  std::unique_ptr<PartitionRoot> root_with_extra = CreateCustomTestRoot(
      [&]() {
        PartitionOptions opts = GetCommonPartitionOptions();
        opts.backup_ref_ptr = PartitionOptions::kEnabled;
        opts.backup_ref_ptr_extra_extras_size = 8;
        return opts;
      }(),
      {});

  ptr1 = static_cast<int64_t*>(root_with_extra->Alloc(8));
  ptr2 = static_cast<int64_t*>(root_with_extra->Alloc(8));

  // This off-by-one overwrites the extra extras and does not corrupt
  // `InSlotMetadata`.
  PA_UNSAFE_TODO(ptr2[1]) = 0;
  root_with_extra->Free(ptr2);
  root_with_extra->Free(ptr1);
#endif  // !PA_BUILDFLAG(HAS_64_BIT_POINTERS)
}

int g_unretained_dangling_raw_ptr_detected_count = 0;

class UnretainedDanglingRawPtrTest : public PartitionAllocTest {
 public:
  void SetUp() override {
    PartitionAllocTest::SetUp();
    g_unretained_dangling_raw_ptr_detected_count = 0;
    old_detected_fn_ = partition_alloc::GetUnretainedDanglingRawPtrDetectedFn();

    partition_alloc::SetUnretainedDanglingRawPtrDetectedFn(
        &UnretainedDanglingRawPtrTest::DanglingRawPtrDetected);
    old_unretained_dangling_ptr_enabled_ =
        partition_alloc::SetUnretainedDanglingRawPtrCheckEnabled(true);
  }
  void TearDown() override {
    partition_alloc::SetUnretainedDanglingRawPtrDetectedFn(old_detected_fn_);
    partition_alloc::SetUnretainedDanglingRawPtrCheckEnabled(
        old_unretained_dangling_ptr_enabled_);
    PartitionAllocTest::TearDown();
  }

 private:
  static void DanglingRawPtrDetected(uintptr_t) {
    g_unretained_dangling_raw_ptr_detected_count++;
  }

  partition_alloc::DanglingRawPtrDetectedFn* old_detected_fn_;
  bool old_unretained_dangling_ptr_enabled_;
};

INSTANTIATE_TEST_SUITE_P(AlternateTestParams,
                         UnretainedDanglingRawPtrTest,
                         testing::ValuesIn(GetPartitionAllocTestParams()));

TEST_P(UnretainedDanglingRawPtrTest, UnretainedDanglingPtrNoReport) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  in_slot_metadata->Acquire();
  EXPECT_TRUE(in_slot_metadata->IsAlive());
  // Allocation is still live, so calling ReportIfDangling() should not result
  // in any detections.
  in_slot_metadata->ReportIfDangling();
  EXPECT_EQ(g_unretained_dangling_raw_ptr_detected_count, 0);
  EXPECT_FALSE(in_slot_metadata->Release());
  allocator.root()->Free(ptr);
}

TEST_P(UnretainedDanglingRawPtrTest, UnretainedDanglingPtrShouldReport) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_TRUE(in_slot_metadata->IsAlive());
  allocator.root()->Free(ptr);
  // At this point, memory shouldn't be alive...
  EXPECT_FALSE(in_slot_metadata->IsAlive());
  // ...and we should report the ptr as dangling.
  in_slot_metadata->ReportIfDangling();
  EXPECT_EQ(g_unretained_dangling_raw_ptr_detected_count, 1);
  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

#if !PA_BUILDFLAG(HAS_64_BIT_POINTERS)
TEST_P(PartitionAllocTest, BackupRefPtrGuardRegion) {
  if (!UseBRPPool()) {
    return;
  }

  size_t alignment = internal::PageAllocationGranularity();

  uintptr_t requested_address;
  memset(&requested_address, internal::kQuarantinedByte,
         sizeof(requested_address));
  requested_address = RoundDownToPageAllocationGranularity(requested_address);

  uintptr_t allocated_address =
      AllocPages(requested_address, alignment, alignment,
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWrite),
                 PageTag::kPartitionAlloc);
  EXPECT_NE(allocated_address, requested_address);

  if (allocated_address) {
    FreePages(allocated_address, alignment);
  }
}
#endif  // !PA_BUILDFLAG(HAS_64_BIT_POINTERS)

#if PA_USE_DEATH_TESTS()
TEST_P(PartitionAllocDeathTest, AcquireAfterQuarantined) {
  if (!UseBRPPool()) {
    return;
  }

  // Allocate memory. The object will be held by allocator and its refcount is
  // equal to zero.
  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  EXPECT_TRUE(in_slot_metadata->IsAliveWithNoKnownRefs());

  // Make the object in-freelist or MO-quarantined.
  allocator.root()->Free(ptr);
  EXPECT_FALSE(in_slot_metadata->IsAlive());
  EXPECT_FALSE(in_slot_metadata->HasNonZeroRefs());

  // Because of PA_CHECK, expect Acquire() always crash if death test is
  // supported.
  EXPECT_DEATH(in_slot_metadata->Acquire(), "");
}

TEST_P(PartitionAllocDeathTest, AcquireRefCountOverflow) {
  if (!UseBRPPool()) {
    return;
  }

  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  // Acquiring when the reference count is at `kMaxPtrCount` or anywhere in the
  // reserved upper half (where the most significant bit of `kPtrCountMask` is
  // set) must fail with a fatal check.
  SetRefCountForTesting(in_slot_metadata, InSlotMetadata::kMaxPtrCount);
  EXPECT_DEATH(in_slot_metadata->Acquire(), "");

  SetRefCountForTesting(in_slot_metadata,
                        InSlotMetadata::kMaxPtrCount + InSlotMetadata::kPtrInc);
  EXPECT_DEATH(in_slot_metadata->Acquire(), "");

  SetRefCountForTesting(in_slot_metadata, InSlotMetadata::kPtrCountMask);
  EXPECT_DEATH(in_slot_metadata->Acquire(), "");

  SetRefCountForTesting(in_slot_metadata, 0);
  allocator.root()->Free(ptr);
}

// `OnRefCountZeroForTesting()` must not reclaim a slot that is still allocated.
TEST_P(PartitionAllocDeathTest, FreeAfterBRPQuarantineOnAllocatedSlot) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto slot_info = SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));

  EXPECT_DEATH(
      internal::QuarantineCoordinator::OnRefCountZeroForTesting(slot_info), "");

  allocator.root()->Free(ptr);
}

// `OnRefCountZeroForTesting()` must not reclaim a freed slot that a `raw_ptr`
// still references.
TEST_P(PartitionAllocDeathTest, FreeAfterBRPQuarantineOnReferencedSlot) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  auto slot_info = SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));

  // The reference keeps the freed slot in BRP quarantine.
  in_slot_metadata->AcquireFromUnprotectedPtr();
  allocator.root()->Free(ptr);
  EXPECT_FALSE(in_slot_metadata->IsAlive());

  EXPECT_DEATH(
      internal::QuarantineCoordinator::OnRefCountZeroForTesting(slot_info), "");

  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  internal::QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// `SlotAddressAndSize::FromBRPPool()` must reject an address in the first
// partition page of a super page, which holds metadata and guard pages.
TEST_P(PartitionAllocDeathTest, SlotAddressAndSizeFromMetadataPage) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  ASSERT_TRUE(ptr);
  const uintptr_t super_page =
      tagging::StripTag(ptr).value() & kSuperPageBaseMask;

  EXPECT_DEATH(
      SlotAddressAndSize::FromBRPPool(tagging::UntaggedAddr::FromUntaggedValue(
          super_page + SystemPageSize())),
      "");

  allocator.root()->Free(ptr);
}
#endif  // PA_USE_DEATH_TESTS()

TEST_P(PartitionAllocTest, RefCountMaxBoundary) {
  if (!UseBRPPool()) {
    return;
  }

  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  // Acquiring one step below `kMaxPtrCount` is valid and reaches
  // `kMaxPtrCount`.
  constexpr auto kPreMaxPtrCount =
      InSlotMetadata::kMaxPtrCount - InSlotMetadata::kPtrInc;
  SetRefCountForTesting(in_slot_metadata, kPreMaxPtrCount);
  in_slot_metadata->Acquire();
  EXPECT_EQ(GetRefCountForTesting(in_slot_metadata),
            InSlotMetadata::kMaxPtrCount);
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_EQ(GetRefCountForTesting(in_slot_metadata), kPreMaxPtrCount);
  SetRefCountForTesting(in_slot_metadata, 0);

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  constexpr auto kPreMaxUnprotectedPtrCount =
      InSlotMetadata::kMaxUnprotectedPtrCount -
      InSlotMetadata::kUnprotectedPtrInc;
  SetUnprotectedRefCountForTesting(in_slot_metadata,
                                   kPreMaxUnprotectedPtrCount);
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(GetUnprotectedRefCountForTesting(in_slot_metadata),
            InSlotMetadata::kMaxUnprotectedPtrCount);
  EXPECT_FALSE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(GetUnprotectedRefCountForTesting(in_slot_metadata),
            kPreMaxUnprotectedPtrCount);
  SetUnprotectedRefCountForTesting(in_slot_metadata, 0);
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

  allocator.root()->Free(ptr);
}

#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

// Allocate memory, and reference it from 3 raw_ptr. Among them 2 will be
// dangling.
TEST_P(PartitionAllocTest, DanglingPtr) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  // Allocate memory, and reference it from 3 raw_ptr.
  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  in_slot_metadata->Acquire();
  in_slot_metadata->Acquire();
  in_slot_metadata->Acquire();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The first raw_ptr stops referencing it, before the memory has been
  // released.
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it. This creates two dangling pointer.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The dangling raw_ptr stop referencing it.
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 1);

  // The dangling raw_ptr stop referencing it again.
  EXPECT_TRUE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 2);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// Allocate memory, and reference it from 3
// raw_ptr<T, DisableDanglingPtrDetection>. Among them 2 will be dangling. This
// doesn't trigger any dangling raw_ptr checks.
TEST_P(PartitionAllocTest, DanglingDanglingPtr) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  // Allocate memory, and reference it from 3 raw_ptr.
  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  in_slot_metadata->AcquireFromUnprotectedPtr();
  in_slot_metadata->AcquireFromUnprotectedPtr();
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The first raw_ptr<T, DisableDanglingPtrDetection> stops referencing it,
  // before the memory has been released.
  EXPECT_FALSE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it. This creates two dangling raw_ptr<T, DisableDanglingPtrDetection>.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The dangling raw_ptr<T, DisableDanglingPtrDetection> stop referencing it.
  EXPECT_FALSE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The dangling raw_ptr<T, DisableDanglingPtrDetection> stop referencing it
  // again.
  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// When 'free' is called, it remain one raw_ptr<> and one
// raw_ptr<T, DisableDanglingPtrDetection>. The raw_ptr<> is released first.
TEST_P(PartitionAllocTest, DanglingMixedReleaseRawPtrFirst) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  // Acquire a raw_ptr<T, DisableDanglingPtrDetection> and a raw_ptr<>.
  in_slot_metadata->AcquireFromUnprotectedPtr();
  in_slot_metadata->Acquire();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<> stops referencing it.
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 1);

  // The raw_ptr<T, DisableDanglingPtrDetection> stop referencing it.
  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 1);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// When 'free' is called, it remain one raw_ptr<> and one
// raw_ptr<T, DisableDanglingPtrDetection>.
// The raw_ptr<T, DisableDanglingPtrDetection> is released first. This
// triggers the dangling raw_ptr<> checks.
TEST_P(PartitionAllocTest, DanglingMixedReleaseDanglingPtrFirst) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  // Acquire a raw_ptr<T, DisableDanglingPtrDetection> and a raw_ptr<>.
  in_slot_metadata->AcquireFromUnprotectedPtr();
  in_slot_metadata->Acquire();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<> stops referencing it.
  EXPECT_FALSE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<T, DisableDanglingPtrDetection> stop referencing it.
  EXPECT_TRUE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 1);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// When 'free' is called, it remains one
// raw_ptr<T, DisableDanglingPtrDetection>, then it is used to acquire one
// dangling raw_ptr<>. Release the raw_ptr<> first.
TEST_P(PartitionAllocTest, DanglingPtrUsedToAcquireNewRawPtr) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  // Acquire a raw_ptr<T, DisableDanglingPtrDetection>.
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it once.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // A raw_ptr<> starts referencing it.
  in_slot_metadata->Acquire();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<> stops referencing it.
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<T, DisableDanglingPtrDetection> stops referencing it.
  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// Same as 'DanglingPtrUsedToAcquireNewRawPtr', but release the
// raw_ptr<T, DisableDanglingPtrDetection> before the raw_ptr<>.
TEST_P(PartitionAllocTest, DanglingPtrUsedToAcquireNewRawPtrVariant) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  // Acquire a raw_ptr<T, DisableDanglingPtrDetection>.
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // A raw_ptr<> starts referencing it.
  in_slot_metadata->Acquire();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<> stops referencing it.
  EXPECT_FALSE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<T, DisableDanglingPtrDetection> stops referencing it.
  EXPECT_TRUE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// Acquire a raw_ptr<T>, and release it before freeing memory. In the
// background, there is one raw_ptr<T, DisableDanglingPtrDetection>. This
// doesn't trigger any dangling raw_ptr<T> checks.
TEST_P(PartitionAllocTest, RawPtrReleasedBeforeFree) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  // Acquire a raw_ptr<T, DisableDanglingPtrDetection> and a raw_ptr<>.
  in_slot_metadata->Acquire();
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Release the raw_ptr<>.
  EXPECT_FALSE(in_slot_metadata->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // Free it.
  allocator.root()->Free(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The raw_ptr<T, DisableDanglingPtrDetection> stop referencing it.
  EXPECT_TRUE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);
}

// Similar to `PartitionAllocTest.DanglingPtr`, but using
// `PartitionRoot::Free<FreeFlags::kSchedulerLoopQuarantine>`.
// 1. `PartitionRoot::Free<kSchedulerLoopQuarantine>`
//   - The allocation is owned by BRP Quarantine as there are two dangling
//   pointers.
// 2. `InSlotMetadata::Release` x 2
//   - The allocation is moved to Scheduler-Loop Quarantine.
// 3. The allocation gets purged from Scheduler-Loop Quarantine.
//   - Actual free happens here.
TEST_P(PartitionAllocTest, DanglingPtrReleaseToSchedulerLoopQuarantine) {
  if (!UseBRPPool()) {
    return;
  }

  CountDanglingRawPtr dangling_checks;

  // Allocate memory, and reference it from 3 raw_ptr.
  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  auto* ref_count =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  ref_count->Acquire();
  ref_count->Acquire();
  ref_count->Acquire();
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  // The first raw_ptr stops referencing it, before the memory has been
  // released.
  EXPECT_FALSE(ref_count->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 0);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);

  internal::ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch(
      allocator.root());

  // Free it. This creates two dangling pointer.
  allocator.root()->Free<FreeFlags::kSchedulerLoopQuarantine>(ptr);
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 0);
  EXPECT_FALSE(branch.IsQuarantined(ptr));

  // The dangling raw_ptr stop referencing it.
  EXPECT_FALSE(ref_count->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 1);
  EXPECT_FALSE(branch.IsQuarantined(ptr));

  // The dangling raw_ptr stop referencing it again.
  // Allocation should not be reclaimed because it is still held by the
  // allocator, in the quarantine.
  EXPECT_TRUE(ref_count->Release());
  EXPECT_EQ(g_dangling_raw_ptr_detected_count, 1);
  EXPECT_EQ(g_dangling_raw_ptr_released_count, 2);

  auto slot_info =
      partition_alloc::SlotAddressAndSize::FromBRPPool(tagging::StripTag(ptr));
  QuarantineCoordinator::OnRefCountZeroForTesting(slot_info);

  EXPECT_TRUE(branch.IsQuarantined(ptr));
  branch.Purge();
}

#if PA_USE_DEATH_TESTS()
// DCHECK message are stripped in official build. It causes death tests with
// matchers to fail.
#if !PA_BUILDFLAG(OFFICIAL) || PA_BUILDFLAG(IS_DEBUG)

// Acquire() once, Release() twice => CRASH
TEST_P(PartitionAllocDeathTest, ReleaseUnderflowRawPtr) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  in_slot_metadata->Acquire();
  EXPECT_FALSE(in_slot_metadata->Release());
  PA_EXPECT_DCHECK_DEATH(in_slot_metadata->Release());
  allocator.root()->Free(ptr);
}

// AcquireFromUnprotectedPtr() once, ReleaseFromUnprotectedPtr() twice => CRASH
TEST_P(PartitionAllocDeathTest, ReleaseUnderflowDanglingPtr) {
  if (!UseBRPPool()) {
    return;
  }

  void* ptr =
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  in_slot_metadata->AcquireFromUnprotectedPtr();
  EXPECT_FALSE(in_slot_metadata->ReleaseFromUnprotectedPtr());
  PA_EXPECT_DCHECK_DEATH(in_slot_metadata->ReleaseFromUnprotectedPtr());
  allocator.root()->Free(ptr);
}

#endif  //! PA_BUILDFLAG(OFFICIAL) || PA_BUILDFLAG(IS_DEBUG)

TEST_P(PartitionAllocDeathTest, AcquireUnprotectedAfterQuarantined) {
  if (!UseBRPPool()) {
    return;
  }

  // Allocate memory. The object will be held by allocator and its refcount is
  // equal to zero.
  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);
  EXPECT_TRUE(in_slot_metadata->IsAliveWithNoKnownRefs());

  // Make the object in-freelist or MO-quarantined.
  allocator.root()->Free(ptr);
  EXPECT_FALSE(in_slot_metadata->IsAlive());
  EXPECT_FALSE(in_slot_metadata->HasNonZeroRefs());

  // Because of PA_CHECK, expect AcquireFromProtectedPtr() always crash
  // if death test is supported.
  EXPECT_DEATH(in_slot_metadata->AcquireFromUnprotectedPtr(), "");
}

TEST_P(PartitionAllocDeathTest, AcquireUnprotectedRefCountOverflow) {
  if (!UseBRPPool()) {
    return;
  }

  uint64_t* ptr = static_cast<uint64_t*>(
      allocator.root()->Alloc(64 - ExtraAllocSize(allocator), type_name));
  ASSERT_TRUE(ptr);
  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(ptr);

  // Acquiring when the unprotected reference count is at
  // `kMaxUnprotectedPtrCount` or anywhere in the reserved upper half must fail
  // with a fatal check.
  SetUnprotectedRefCountForTesting(in_slot_metadata,
                                   InSlotMetadata::kMaxUnprotectedPtrCount);
  EXPECT_DEATH(in_slot_metadata->AcquireFromUnprotectedPtr(), "");

  SetUnprotectedRefCountForTesting(in_slot_metadata,
                                   InSlotMetadata::kMaxUnprotectedPtrCount +
                                       InSlotMetadata::kUnprotectedPtrInc);
  EXPECT_DEATH(in_slot_metadata->AcquireFromUnprotectedPtr(), "");

  SetUnprotectedRefCountForTesting(in_slot_metadata,
                                   InSlotMetadata::kUnprotectedPtrCountMask);
  EXPECT_DEATH(in_slot_metadata->AcquireFromUnprotectedPtr(), "");

  SetUnprotectedRefCountForTesting(in_slot_metadata, 0);
  allocator.root()->Free(ptr);
}
#endif  // PA_USE_DEATH_TESTS()
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

TEST_P(PartitionAllocTest, ReservationOffset) {
  static constexpr uint16_t kOffsetTagNotAllocated =
      std::numeric_limits<uint16_t>::max();
  static constexpr uint16_t kOffsetTagNormalBuckets =
      std::numeric_limits<uint16_t>::max() - 1;

  ReservationOffsetTable table = allocator.root()->GetReservationOffsetTable();

  // For normal buckets_, offset should be kOffsetTagNormalBuckets.
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  UntaggedAddr address = tagging::StripTag(ptr);
  EXPECT_EQ(kOffsetTagNormalBuckets,
            *table.GetOffsetPointerForTesting(address));
  allocator.root()->Free(ptr);

  // For direct-map,
  size_t large_size = kSuperPageSize * 5 + PartitionPageSize() * .5f;
  ASSERT_GT(large_size, BucketIndexLookup::kMaxBucketSize);
  ptr = allocator.root()->Alloc(large_size, type_name);
  EXPECT_TRUE(ptr);
  address = tagging::StripTag(ptr);
  EXPECT_EQ(0U, *table.GetOffsetPointerForTesting(address));
  EXPECT_EQ(1U, *table.GetOffsetPointerForTesting(address + kSuperPageSize));
  EXPECT_EQ(2U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 2));
  EXPECT_EQ(3U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 3));
  EXPECT_EQ(4U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 4));
  EXPECT_EQ(5U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 5));

  // In-place realloc doesn't affect the offsets.
  void* new_ptr = allocator.root()->Realloc(ptr, large_size * .8, type_name);
  EXPECT_EQ(new_ptr, ptr);
  EXPECT_EQ(0U, *table.GetOffsetPointerForTesting(address));
  EXPECT_EQ(1U, *table.GetOffsetPointerForTesting(address + kSuperPageSize));
  EXPECT_EQ(2U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 2));
  EXPECT_EQ(3U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 3));
  EXPECT_EQ(4U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 4));
  EXPECT_EQ(5U,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 5));

  allocator.root()->Free(ptr);
  // After free, the offsets must be kOffsetTagNotAllocated.
  EXPECT_EQ(kOffsetTagNotAllocated, *table.GetOffsetPointerForTesting(address));
  EXPECT_EQ(kOffsetTagNotAllocated,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize));
  EXPECT_EQ(kOffsetTagNotAllocated,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 2));
  EXPECT_EQ(kOffsetTagNotAllocated,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 3));
  EXPECT_EQ(kOffsetTagNotAllocated,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 4));
  EXPECT_EQ(kOffsetTagNotAllocated,
            *table.GetOffsetPointerForTesting(address + kSuperPageSize * 5));
}

TEST_P(PartitionAllocTest, GetReservationStart) {
  size_t large_size = kSuperPageSize * 3 + PartitionPageSize() * .5f;
  ASSERT_GT(large_size, BucketIndexLookup::kMaxBucketSize);
  void* ptr = allocator.root()->Alloc(large_size, type_name);
  EXPECT_TRUE(ptr);
  UntaggedSlotStart slot_start = SlotStart::Unchecked(ptr).StripTag();
  uintptr_t reservation_start = slot_start.value() - PartitionPageSize();
  EXPECT_EQ(0U, reservation_start & DirectMapAllocationGranularityOffsetMask());

  ReservationOffsetTable table = allocator.root()->GetReservationOffsetTable();

  UntaggedAddr address = tagging::StripTag(ptr);
  for (size_t delta = 0; delta < large_size; ++delta) {
    uintptr_t address2 = table.GetDirectMapReservationStart(address + delta) +
                         PartitionPageSize();
    EXPECT_EQ(slot_start.value(), address2);
  }

  EXPECT_EQ(reservation_start,
            table.GetDirectMapReservationStart(slot_start.AsUntaggedAddr()));

  allocator.root()->Free(ptr);
}

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
// Direct-mapped reservations are transient, and are placed at the top of the
// pool, whereas normal bucket super pages are placed at the bottom. See
// AddressPoolManager::ReservationLifetime.
TEST_P(PartitionAllocTest, DirectMapIsAllocatedFromTopOfPool) {
  void* small_ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  ASSERT_TRUE(small_ptr);
  size_t large_size = kSuperPageSize * 3 + PartitionPageSize() * .5f;
  ASSERT_GT(large_size, BucketIndexLookup::kMaxBucketSize);
  void* large_ptr = allocator.root()->Alloc(large_size, type_name);
  ASSERT_TRUE(large_ptr);
  void* large_ptr2 = allocator.root()->Alloc(large_size, type_name);
  ASSERT_TRUE(large_ptr2);

  UntaggedAddr small_address = tagging::StripTag(small_ptr);
  UntaggedAddr large_address = tagging::StripTag(large_ptr);
  UntaggedAddr large_address2 = tagging::StripTag(large_ptr2);
  auto small_info = PartitionAddressSpace::GetPoolInfo(small_address);
  auto large_info = PartitionAddressSpace::GetPoolInfo(large_address);
  ASSERT_EQ(small_info.handle, large_info.handle);
  const size_t pool_size = ~large_info.base_mask + 1;

  // Other tests and allocations in this process share the pool, so don't
  // expect exact addresses. However, normal bucket super pages should be in the
  // bottom half of the pool, and direct-mapped ones in the top half, growing
  // downward.
  EXPECT_LT(small_info.offset, pool_size / 2);
  EXPECT_GE(large_info.offset, pool_size / 2);
  EXPECT_LT(large_info.offset, pool_size);
  EXPECT_LT(large_address2, large_address);

  allocator.root()->Free(large_ptr2);
  allocator.root()->Free(large_ptr);
  allocator.root()->Free(small_ptr);
}
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)

TEST_P(PartitionAllocTest, CheckReservationType) {
  ReservationOffsetTable table = allocator.root()->GetReservationOffsetTable();
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  EXPECT_TRUE(ptr);
  UntaggedAddr address = tagging::StripTag(ptr);
  UntaggedAddr address_to_check = address;
  EXPECT_FALSE(table.IsReservationStart(address_to_check));
  EXPECT_TRUE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_FALSE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  address_to_check = address + (kTestAllocSize - 1);
  EXPECT_FALSE(table.IsReservationStart(address_to_check));
  EXPECT_TRUE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_FALSE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  address_to_check = UntaggedAddr::FromUntaggedValue(
      partition_alloc::internal::base::bits::AlignDown(address.value(),
                                                       kSuperPageSize));
  EXPECT_TRUE(table.IsReservationStart(address_to_check));
  EXPECT_TRUE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_FALSE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  allocator.root()->Free(ptr);
  // Freeing keeps a normal-bucket super page in memory.
  address_to_check = UntaggedAddr::FromUntaggedValue(
      partition_alloc::internal::base::bits::AlignDown(address.value(),
                                                       kSuperPageSize));
  EXPECT_TRUE(table.IsReservationStart(address_to_check));
  EXPECT_TRUE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_FALSE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));

  size_t large_size = 2 * kSuperPageSize;
  ASSERT_GT(large_size, BucketIndexLookup::kMaxBucketSize);
  ptr = allocator.root()->Alloc(large_size, type_name);
  EXPECT_TRUE(ptr);
  address = tagging::StripTag(ptr);
  address_to_check = address;
  EXPECT_FALSE(table.IsReservationStart(address_to_check));
  EXPECT_FALSE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  address_to_check = UntaggedAddr::FromUntaggedValue(
      partition_alloc::internal::base::bits::AlignUp(address.value(),
                                                     kSuperPageSize));
  EXPECT_FALSE(table.IsReservationStart(address_to_check));
  EXPECT_FALSE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  address_to_check = address + (large_size - 1);
  EXPECT_FALSE(table.IsReservationStart(address_to_check));
  EXPECT_FALSE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  address_to_check = UntaggedAddr::FromUntaggedValue(
      partition_alloc::internal::base::bits::AlignDown(address.value(),
                                                       kSuperPageSize));
  EXPECT_TRUE(table.IsReservationStart(address_to_check));
  EXPECT_FALSE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_TRUE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                            allocator.root()));
  allocator.root()->Free(ptr);
  // Freeing releases direct-map super pages.
  address_to_check = UntaggedAddr::FromUntaggedValue(
      partition_alloc::internal::base::bits::AlignDown(address.value(),
                                                       kSuperPageSize));

  EXPECT_FALSE(
      IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  EXPECT_FALSE(
      IsManagedByDirectMapForTesting(address_to_check, allocator.root()));
  EXPECT_FALSE(IsManagedByNormalBucketsOrDirectMapForTesting(address_to_check,
                                                             allocator.root()));

  // Since death test launches a new process, it may cause memory allocation
  // and the allocated memory may contain the system pages which have been
  // just freed, c.f. `allocator.root()->Free(ptr)`. In the case,
  //   EXPECT_FALSE(
  //   IsManagedByNormalBucketsForTesting(address_to_check, allocator.root()));
  // will fail because the `address_to_check` points to an allocated memory
  // region. This will cause flaky test failure of `CheckReservationType`.

  // DCHECKs don't work with EXPECT_DEATH on official builds.
#if PA_BUILDFLAG(DCHECKS_ARE_ON) && \
    (!PA_BUILDFLAG(OFFICIAL) || PA_BUILDFLAG(IS_DEBUG))
  // Expect to DCHECK on unallocated region.
  EXPECT_DEATH_IF_SUPPORTED(table.IsReservationStart(address_to_check), "");
#endif  //  PA_BUILDFLAG(DCHECKS_ARE_ON) && (!PA_BUILDFLAG(OFFICIAL)
        //  || PA_BUILDFLAG(IS_DEBUG))
}

TEST_P(PartitionAllocTest, IsAlwaysDirectMapped) {
  static_assert(!IsAlwaysDirectMapped(BucketIndexLookup::kMaxBucketSize));
  static_assert(IsAlwaysDirectMapped(BucketIndexLookup::kMaxBucketSize + 1));

  for (size_t size : {BucketIndexLookup::kMaxBucketSize + 1,
                      2 * BucketIndexLookup::kMaxBucketSize}) {
    SCOPED_TRACE(size);
    ASSERT_TRUE(IsAlwaysDirectMapped(size));

    void* ptr = allocator.root()->Alloc(size, type_name);
    ASSERT_TRUE(ptr);
    EXPECT_TRUE(IsManagedByDirectMapForTesting(tagging::StripTag(ptr),
                                               allocator.root()));
    allocator.root()->Free(ptr);

    ptr = allocator.root()->AlignedAlloc(64, size);
    ASSERT_TRUE(ptr);
    EXPECT_TRUE(IsManagedByDirectMapForTesting(tagging::StripTag(ptr),
                                               allocator.root()));
    allocator.root()->Free(ptr);
  }
}

// Test for crash http://crbug.com/1169003.
TEST_P(PartitionAllocTest, CrossPartitionRootRealloc) {
  // Size is large enough to satisfy it from a single-slot slot span
  size_t test_size = MaxRegularSlotSpanSize() - ExtraAllocSize(allocator);
  void* ptr = allocator.root()->Alloc<AllocFlags::kReturnNull>(test_size);
  EXPECT_TRUE(ptr);

  // Create new root and call PurgeMemory to simulate ConfigurePartitions().
  allocator.root()->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans |
                                PurgeFlags::kDiscardUnusedSystemPages);
  std::unique_ptr<PartitionRoot> new_root = CreateCustomTestRoot(
      GetCommonPartitionOptions(),
      PartitionTestOptions{.set_bucket_distribution = true});

  // Realloc from |allocator.root()| into |new_root|.
  void* ptr2 = new_root->Realloc<AllocFlags::kReturnNull>(ptr, test_size + 1024,
                                                          nullptr);
  EXPECT_TRUE(ptr2);
  PA_EXPECT_PTR_NE(ptr, ptr2);
}

// Verifies that when `new_root->Realloc()` resizes a direct-mapped allocation
// in place inside `old_root`, observer hooks receive `old_root`'s metadata
// rather than `new_root`'s.
TEST_P(PartitionAllocTest, CrossPartitionRootInPlaceReallocObserverHooks) {
  struct TestCase {
    bool old_brp;
    TagViolationReportingMode old_mte_mode;
    TagViolationReportingMode new_mte_mode;
  };
  const TestCase kTestCases[] = {
      {true, TagViolationReportingMode::kSynchronous,
       TagViolationReportingMode::kAsynchronous},
      {false, TagViolationReportingMode::kAsynchronous,
       TagViolationReportingMode::kSynchronous},
  };

  for (const TestCase& tc : kTestCases) {
    SCOPED_TRACE(tc.old_brp);
    PartitionOptions old_opts = GetCommonPartitionOptions();
    PartitionOptions new_opts = GetCommonPartitionOptions();
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    old_opts.backup_ref_ptr =
        tc.old_brp ? PartitionOptions::kEnabled : PartitionOptions::kDisabled;
    new_opts.backup_ref_ptr =
        tc.old_brp ? PartitionOptions::kDisabled : PartitionOptions::kEnabled;
#endif
    old_opts.memory_tagging = {
        .enabled = PartitionOptions::kEnabled,
        .reporting_mode = tc.old_mte_mode,
    };
    new_opts.memory_tagging = {
        .enabled = PartitionOptions::kEnabled,
        .reporting_mode = tc.new_mte_mode,
    };

    std::unique_ptr<PartitionRoot> old_root =
        CreateCustomTestRoot(old_opts, {.set_bucket_distribution = true});
    std::unique_ptr<PartitionRoot> new_root =
        CreateCustomTestRoot(new_opts, {.set_bucket_distribution = true});

    // Downsizing above `kMinDirectMappedDownsize` lets
    // `TryReallocInPlaceForDirectMap()` succeed in place on `old_root`.
    constexpr size_t kInitialSize = kMinDirectMappedDownsize + 1;
    constexpr size_t kNewSize = kMinDirectMappedDownsize;
    constexpr char kReallocType[] = "ReallocType";

    void* ptr = old_root->Alloc(kInitialSize);
    ASSERT_TRUE(ptr);

    // Observer hooks are process-wide non-capturing function pointers; filter
    // by `target_ptr` to ignore concurrent allocations on other threads.
    static std::atomic<void*> target_ptr = nullptr;
    static std::optional<FreeNotificationData> free_data;
    static std::optional<AllocationNotificationData> alloc_data;
    free_data.reset();
    alloc_data.reset();
    target_ptr.store(ptr, std::memory_order_relaxed);

    PartitionAllocHooks::SetObserverHooks(
        [](const AllocationNotificationData& data) {
          if (data.address() &&
              data.address() == target_ptr.load(std::memory_order_relaxed)) {
            alloc_data = data;
          }
        },
        [](const FreeNotificationData& data) {
          if (data.address() &&
              data.address() == target_ptr.load(std::memory_order_relaxed)) {
            free_data = data;
          }
        });
    void* new_ptr =
        new_root->Realloc<AllocFlags::kReturnNull>(ptr, kNewSize, kReallocType);
    PartitionAllocHooks::SetObserverHooks(nullptr, nullptr);
    target_ptr.store(nullptr, std::memory_order_relaxed);

    EXPECT_EQ(new_ptr, ptr);
    if (new_ptr) {
      (new_ptr == ptr ? old_root : new_root)->Free(new_ptr);
    }

    ASSERT_TRUE(free_data.has_value());
    ASSERT_TRUE(alloc_data.has_value());
    EXPECT_EQ(alloc_data->size(), kNewSize);
    EXPECT_EQ(alloc_data->type_name(), kReallocType);
    EXPECT_EQ(alloc_data->flags(), AllocFlags::kReturnNull);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    EXPECT_EQ(alloc_data->brp_enabled(), tc.old_brp);
#endif
    if (old_root->IsMemoryTaggingEnabled()) {
      EXPECT_EQ(free_data->mte_reporting_mode(), tc.old_mte_mode);
      EXPECT_EQ(alloc_data->mte_reporting_mode(), tc.old_mte_mode);
    }
  }
}

TEST_P(PartitionAllocTest, FastPathOrReturnNull) {
  size_t allocation_size = 64;
  // The very first allocation is never a fast path one, since it needs a new
  // super page and a new partition page.
  EXPECT_FALSE(allocator.root()->Alloc<AllocFlags::kFastPathOrReturnNull>(
      allocation_size, ""));
  void* ptr = allocator.root()->Alloc(allocation_size);
  ASSERT_TRUE(ptr);

  // Next one is, since the partition page has been activated.
  void* ptr2 = allocator.root()->Alloc<AllocFlags::kFastPathOrReturnNull>(
      allocation_size, "");
  EXPECT_TRUE(ptr2);

  // First allocation of a different bucket is slow.
  EXPECT_FALSE(allocator.root()->Alloc<AllocFlags::kFastPathOrReturnNull>(
      2 * allocation_size, ""));

  size_t allocated_size = 2 * allocation_size;
  std::vector<void*> ptrs;
  while (void* new_ptr =
             allocator.root()->Alloc<AllocFlags::kFastPathOrReturnNull>(
                 allocation_size, "")) {
    ptrs.push_back(new_ptr);
    allocated_size += allocation_size;
  }
  EXPECT_LE(allocated_size,
            PartitionPageSize() * kMaxPartitionPagesPerRegularSlotSpan);

  for (void* ptr_to_free : ptrs) {
    allocator.root()->Free<FreeFlags::kNoHooks>(ptr_to_free);
  }

  allocator.root()->Free<FreeFlags::kNoHooks>(ptr);
  allocator.root()->Free<FreeFlags::kNoHooks>(ptr2);
}

#if PA_USE_DEATH_TESTS()

#if PA_CONFIG(THREAD_CACHE_SUPPORTED)
TEST_P(PartitionAllocDeathTest, IntendedLeakCannotCoexistWithThreadCache) {
  PartitionOptions opts = GetCommonPartitionOptions();
  opts.thread_cache = PartitionOptions::kEnabled;
  opts.intended_leak = PartitionOptions::kEnabled;
  PA_EXPECT_CHECK_DEATH_WITH(
      CreateCustomTestRoot(opts, {}),
      "Check failed.*opts\\.thread_cache == PartitionOptions::kDisabled");
}
#endif  // PA_CONFIG(THREAD_CACHE_SUPPORTED)

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
TEST_P(PartitionAllocDeathTest, IntendedLeakCannotCoexistWithBRP) {
  PartitionOptions opts = GetCommonPartitionOptions();
  opts.thread_cache = PartitionOptions::kDisabled;
  opts.backup_ref_ptr = PartitionOptions::kEnabled;
  opts.intended_leak = PartitionOptions::kEnabled;
  PA_EXPECT_CHECK_DEATH_WITH(CreateCustomTestRoot(opts, {}),
                             "Check failed.*!brp_enabled\\(\\)");
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

// DCHECK message are stripped in official build. It causes death tests with
// matchers to fail.
#if !PA_BUILDFLAG(OFFICIAL) || PA_BUILDFLAG(IS_DEBUG)

TEST_P(PartitionAllocDeathTest, CheckTriggered) {
  PA_EXPECT_DCHECK_DEATH_WITH(PA_CHECK(5 == 7), "Check failed.*5 == 7");
  EXPECT_DEATH(PA_CHECK(5 == 7), "Check failed.*5 == 7");
}

#endif  // !PA_BUILDFLAG(OFFICIAL) && PA_BUILDFLAG(IS_DEBUG)
#endif  // PA_USE_DEATH_TESTS()

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && PA_USE_DEATH_TESTS() && \
    PA_CONFIG(HAS_ATFORK_HANDLER)

namespace {

PA_NOINLINE void FreeForTest(void* data) {
  free(data);
}

class ThreadDelegateForPreforkHandler
    : public base::PlatformThreadForTesting::Delegate {
 public:
  ThreadDelegateForPreforkHandler(std::atomic<bool>& please_stop,
                                  std::atomic<int>& started_threads,
                                  const int alloc_size)
      : please_stop_(please_stop),
        started_threads_(started_threads),
        alloc_size_(alloc_size) {}

  void ThreadMain() override {
    started_threads_++;
    while (!please_stop_.load(std::memory_order_relaxed)) {
      void* ptr = malloc(alloc_size_);

      // A simple malloc() / free() pair can be discarded by the compiler (and
      // is), making the test fail. It is sufficient to make |FreeForTest()| a
      // PA_NOINLINE function for the call to not be eliminated, but it is
      // required.
      FreeForTest(ptr);
    }
  }

 private:
  std::atomic<bool>& please_stop_;
  std::atomic<int>& started_threads_;
  const int alloc_size_;
};

}  // namespace

// Verifies that PartitionAlloc's prefork and postfork handlers prevent
// deadlocks when `fork()` is called while other threads are concurrently
// calling `malloc()` and `free()`.
TEST(PartitionAllocPreforkTest, PreforkHandler) {
  // Force `"fast"` death test style (`fork()` without `exec()`) so
  // `EXPECT_EXIT()` exercises the `pthread_atfork()` handlers in the forked
  // child instead of re-executing the test binary under `"threadsafe"` mode.
  GTEST_FLAG_SET(death_test_style, "fast");

  std::atomic<bool> please_stop;
  std::atomic<int> started_threads{0};

  // Continuously allocates / frees memory, bypassing the thread cache. This
  // makes it likely that this thread will own the lock, and that the
  // EXPECT_EXIT() part will deadlock.
  constexpr size_t kAllocSize = ThreadCache::kLargeSizeThreshold + 1;
  ThreadDelegateForPreforkHandler delegate(please_stop, started_threads,
                                           kAllocSize);

  constexpr int kThreads = 4;
  base::PlatformThreadHandle thread_handles[kThreads];
  for (auto& thread_handle : thread_handles) {
    base::PlatformThreadForTesting::Create(0, &delegate, &thread_handle);
  }
  // Make sure all threads are actually already running.
  while (started_threads != kThreads) {
  }

  // Call `std::_Exit(1)` instead of `std::exit(1)` to avoid running
  // `atexit()` handlers and C++ static destructors (such as
  // `XmlUnitTestResultPrinter`) in the forked child process, which would
  // prematurely close the test runner's XML output stream and cause
  // `"UNKNOWN"` test status.
  EXPECT_EXIT(
      {
        void* ptr = malloc(kAllocSize);
        FreeForTest(ptr);
        std::_Exit(1);
      },
      ::testing::ExitedWithCode(1), "");

  please_stop.store(true);
  for (auto& thread_handle : thread_handles) {
    base::PlatformThreadForTesting::Join(thread_handle);
  }
}

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_USE_DEATH_TESTS() && PA_CONFIG(HAS_ATFORK_HANDLER)

// Checks the bucket index logic.
TEST_P(PartitionAllocTest, GetIndex) {
  BucketDistribution distribution = allocator.root()->GetBucketDistribution();

  for (size_t size = 0; size <= BucketIndexLookup::kMaxBucketSize; size++) {
    uint16_t index = PartitionRoot::SizeToBucketIndex(size, distribution);
    ASSERT_LT(index, BucketIndexLookup::kNumBuckets);

    size_t bucket_size = BucketIndexLookup::GetBucketSize(index);
    ASSERT_LE(size, bucket_size);
    ASSERT_EQ(bucket_size % kAlignment, 0u);

    size_t minimum_required_size = size == 0 ? 1 : size;
    minimum_required_size =
        base::bits::AlignUp(minimum_required_size, kAlignment);
    double waste_rate =
        1 - static_cast<double>(minimum_required_size) / bucket_size;
    ASSERT_LE(waste_rate, 1.0 / 4);
    if (distribution == PartitionRoot::BucketDistribution::kDenser) {
      ASSERT_LE(waste_rate, 1. / 8);
    }
  }

  // Beyond `kMaxBucketSize`.
  ASSERT_EQ(PartitionRoot::SizeToBucketIndex(
                BucketIndexLookup::kMaxBucketSize + 1, distribution),
            BucketIndexLookup::kNumBuckets);
  ASSERT_EQ(PartitionRoot::SizeToBucketIndex(std::numeric_limits<size_t>::max(),
                                             distribution),
            BucketIndexLookup::kNumBuckets);

  // Make sure that power-of-two have exactly matching buckets_.
  for (size_t size = BucketIndexLookup::kMinBucketSize;
       size <= BucketIndexLookup::kMaxBucketSize; size <<= 1) {
    uint16_t index = PartitionRoot::SizeToBucketIndex(size, distribution);
    ASSERT_EQ(BucketIndexLookup::GetBucketSize(index), size);
  }
}

// Used to check alignment. If the compiler understands the annotations, the
// zeroing in the constructor uses aligned SIMD instructions.
TEST_P(PartitionAllocTest, MallocFunctionAnnotations) {
  struct TestStruct {
    uint64_t a = 0;
    uint64_t b = 0;
  };

  void* buffer = Alloc(sizeof(TestStruct));
  // Should use "mov*a*ps" on x86_64.
  auto* x = new (buffer) TestStruct();

  EXPECT_EQ(x->a, 0u);
  Free(buffer);
}

// Test that the ConfigurablePool works properly.
TEST_P(PartitionAllocTest, ConfigurablePool) {
  EXPECT_FALSE(IsConfigurablePoolAvailable());

  // The rest is only applicable to 64-bit mode
#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
  // Repeat the test for every possible Pool size
  const size_t max_pool_size = PartitionAddressSpace::ConfigurablePoolMaxSize();
  const size_t min_pool_size = PartitionAddressSpace::ConfigurablePoolMinSize();
  for (size_t pool_size = max_pool_size; pool_size >= min_pool_size;
       pool_size /= 2) {
    PA_DCHECK(std::has_single_bit(pool_size));
    EXPECT_FALSE(IsConfigurablePoolAvailable());
    uintptr_t pool_base =
        AllocPages(pool_size, pool_size,
                   PageAccessibilityConfiguration(
                       PageAccessibilityConfiguration::kInaccessible),
                   PageTag::kPartitionAlloc);
    EXPECT_NE(0u, pool_base);
    PartitionAddressSpace::InitConfigurablePool({
        .pool_base = pool_base,
        .size = pool_size,
    });

    EXPECT_TRUE(IsConfigurablePoolAvailable());

    PartitionOptions opts = GetCommonPartitionOptions();
    opts.use_configurable_pool = PartitionOptions::kAllowed;
    std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(
        opts, PartitionTestOptions{.uncap_empty_slot_span_memory = true,
                                   .set_bucket_distribution = true});

    const size_t count = 250;
    std::vector<void*> allocations(count, nullptr);
    for (size_t i = 0; i < count; ++i) {
      const size_t size =
          PA_UNSAFE_TODO(kTestSizes[base::RandGenerator(kTestSizesCount)]);
      allocations[i] = root->Alloc(size);
      EXPECT_NE(nullptr, allocations[i]);
      // We don't Untag allocations here because MTE is disabled for
      // configurable pools used by V8.
      // https://bugs.chromium.org/p/v8/issues/detail?id=13117
      uintptr_t allocation_base = reinterpret_cast<uintptr_t>(allocations[i]);
      EXPECT_EQ(allocation_base, UntagPtr(allocations[i]));
      EXPECT_TRUE(allocation_base >= pool_base &&
                  allocation_base < pool_base + pool_size);
    }

    PartitionRoot::DeleteForTesting(root.release());
    PartitionAddressSpace::UninitConfigurablePoolForTesting();
    FreePages(pool_base, pool_size);
  }

#endif  // PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
}

#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && PA_BUILDFLAG(ENABLE_PKEYS)

namespace {

void VerifyAllocationHasPkey(void* ptr, int pkey) {
  volatile uint32_t* typed_ptr = static_cast<volatile uint32_t*>(ptr);
  *typed_ptr = 42;
  EXPECT_EQ(42u, *typed_ptr);

  // Each protection key occupies 2 bits in the PKRU register (at bit offset
  // `2 * pkey`). Verify that write access is currently enabled for `pkey`, then
  // set its write-disable bit in the death test to check that writing to `ptr`
  // triggers a PKU fault.
  const uint32_t pkru = Rdpkru();
  const uint32_t disable_write_mask = static_cast<uint32_t>(PKEY_DISABLE_WRITE)
                                      << (2 * pkey);
  ASSERT_EQ(0u, pkru & disable_write_mask);
  EXPECT_DEATH_IF_SUPPORTED(
      {
        Wrpkru(pkru | disable_write_mask);
        *typed_ptr = 99;
      },
      "");
}

}  // namespace

TEST_P(PartitionAllocTest, ConfigurablePoolPkey) {
  int pkey = PkeyAlloc(0);
  if (pkey == kInvalidPkey) {
    // `PA_BUILDFLAG(ENABLE_PKEYS)` is unconditionally enabled at compile time
    // on all x64 Linux/ChromeOS builds, but the test binary may run on an x64
    // CPU/VM that does not support PKU at runtime, in which case `PkeyAlloc`
    // fails and returns `kInvalidPkey`.
    GTEST_SKIP();
  }
  ASSERT_NE(pkey, kDefaultPkey);

  const size_t pool_size = PartitionAddressSpace::ConfigurablePoolMinSize();
  EXPECT_FALSE(IsConfigurablePoolAvailable());
  uintptr_t pool_base =
      AllocPages(pool_size, pool_size,
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kInaccessible),
                 PageTag::kPartitionAlloc);
  ASSERT_NE(0u, pool_base);
  PA_PCHECK(PkeyMprotect(reinterpret_cast<void*>(pool_base), pool_size,
                         PROT_NONE, pkey) == 0);
  PartitionAddressSpace::InitConfigurablePool({
      .pool_base = pool_base,
      .size = pool_size,
      .pkey = pkey,
  });
  EXPECT_TRUE(IsConfigurablePoolAvailable());

  PartitionOptions opts = GetCommonPartitionOptions();
  opts.use_configurable_pool = PartitionOptions::kAllowed;
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(
      opts, PartitionTestOptions{.uncap_empty_slot_span_memory = true,
                                 .set_bucket_distribution = true});

  const size_t direct_map_size = BucketIndexLookup::kMaxBucketSize + 1;
  void* ptr1 = root->Alloc(direct_map_size);
  ASSERT_NE(nullptr, ptr1);
  VerifyAllocationHasPkey(ptr1, pkey);

  // Freeing a direct-mapped allocation calls `UnreserveAndDecommit`. Check that
  // reallocating those pages preserves `pkey`.
  root->Free(ptr1);
  void* ptr2 = root->Alloc(direct_map_size);
  ASSERT_EQ(ptr1, ptr2);
  VerifyAllocationHasPkey(ptr2, pkey);
  root->Free(ptr2);

  // Also check normal bucket allocations reusing the `UnreserveAndDecommit`ted
  // superpage at the start of the pool.
  void* bucket_ptr = root->Alloc(kTestAllocSize);
  ASSERT_NE(nullptr, bucket_ptr);
  VerifyAllocationHasPkey(bucket_ptr, pkey);

  root->Free(bucket_ptr);
  PartitionRoot::DeleteForTesting(root.release());
  PartitionAddressSpace::UninitConfigurablePoolForTesting();
  FreePages(pool_base, pool_size);
  PkeyFree(pkey);
}

#endif  // PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && PA_BUILDFLAG(ENABLE_PKEYS)

#if PA_BUILDFLAG(IS_FUCHSIA) && PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
// Test that the ConfigurablePool works when backed by a child VMAR.
TEST_P(PartitionAllocTest, ConfigurablePoolChildVmar) {
  EXPECT_FALSE(IsConfigurablePoolAvailable());

  const size_t pool_size = PartitionAddressSpace::ConfigurablePoolMinSize();
  PA_DCHECK(std::has_single_bit(pool_size));
  const zx_vm_option_t align_flag =
      static_cast<zx_vm_option_t>(std::countr_zero(pool_size))
      << ZX_VM_ALIGN_BASE;

  zx::vmar child_vmar;
  zx_vaddr_t pool_base = 0;
  zx_status_t status = zx::vmar::root_self()->allocate(
      ZX_VM_CAN_MAP_READ | ZX_VM_CAN_MAP_WRITE | ZX_VM_CAN_MAP_SPECIFIC |
          align_flag,
      /*vmar_offset=*/0, pool_size, &child_vmar, &pool_base);
  ASSERT_EQ(ZX_OK, status);
  ASSERT_NE(0u, pool_base);

  zx::vmo vmo;
  ASSERT_EQ(ZX_OK, zx::vmo::create(pool_size, /*options=*/0, &vmo));
  zx_vaddr_t mapped_base = 0;
  ASSERT_EQ(ZX_OK, child_vmar.map(ZX_VM_SPECIFIC, /*vmar_offset=*/0, vmo,
                                  /*vmo_offset=*/0, pool_size, &mapped_base));
  ASSERT_EQ(pool_base, mapped_base);

  PartitionAddressSpace::InitConfigurablePool({
      .pool_base = pool_base,
      .size = pool_size,
      .vmar = child_vmar.borrow(),
  });
  EXPECT_TRUE(IsConfigurablePoolAvailable());
  EXPECT_EQ(child_vmar.borrow(),
            PartitionAddressSpace::GetConfigurablePoolVmar());

  PartitionOptions opts = GetCommonPartitionOptions();
  opts.use_configurable_pool = PartitionOptions::kAllowed;
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(
      opts, PartitionTestOptions{.uncap_empty_slot_span_memory = true,
                                 .set_bucket_distribution = true});

  const size_t count = 250;
  std::vector<void*> allocations(count, nullptr);
  for (size_t i = 0; i < count; ++i) {
    const size_t size =
        PA_UNSAFE_TODO(kTestSizes[base::RandGenerator(kTestSizesCount)]);
    allocations[i] = root->Alloc(size);
    ASSERT_NE(nullptr, allocations[i]);
    *static_cast<uint8_t*>(allocations[i]) = 0x5a;
    EXPECT_EQ(0x5a, *static_cast<uint8_t*>(allocations[i]));
    uintptr_t allocation_base = reinterpret_cast<uintptr_t>(allocations[i]);
    EXPECT_TRUE(allocation_base >= pool_base &&
                allocation_base < pool_base + pool_size);
  }

  for (void* ptr : allocations) {
    root->Free(ptr);
  }
  root->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans |
                    PurgeFlags::kDiscardUnusedSystemPages);

  PartitionRoot::DeleteForTesting(root.release());
  PartitionAddressSpace::UninitConfigurablePoolForTesting();
  ASSERT_EQ(ZX_OK, child_vmar.destroy());
}
#endif  // PA_BUILDFLAG(IS_FUCHSIA) && PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)

TEST_P(PartitionAllocTest, EmptySlotSpanSizeIsCapped) {
  // Use another root, since the ones from the test harness disable the empty
  // slot span size cap.
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(
      GetCommonPartitionOptions(),
      PartitionTestOptions{.set_bucket_distribution = true});

  // Allocate some memory, don't free it to keep committed memory.
  std::vector<void*> allocated_memory;
  const size_t size = SystemPageSize();
  const size_t count = 400;
  for (size_t i = 0; i < count; i++) {
    void* ptr = root->Alloc(size);
    allocated_memory.push_back(ptr);
  }
  ASSERT_GE(
      root->total_size_of_committed_pages_.load(std::memory_order_relaxed),
      size * count);

  // To create empty slot spans, allocate from single-slot slot spans, 128kiB at
  // a time.
  std::vector<void*> single_slot_allocated_memory;
  constexpr size_t single_slot_count = kDefaultEmptySlotSpanRingSize - 1;
  const size_t single_slot_size = MaxRegularSlotSpanSize() + 1;
  // Make sure that even with allocation size rounding up, a single allocation
  // is still below the threshold.
  ASSERT_LT(MaxRegularSlotSpanSize() * 2,
            ((count * size) >> root->max_empty_slot_spans_dirty_bytes_shift_));
  for (size_t i = 0; i < single_slot_count; i++) {
    void* ptr = root->Alloc(single_slot_size);
    single_slot_allocated_memory.push_back(ptr);
  }

  // Free everything at once, creating as many empty slot spans as there are
  // allocations (since they are from single-slot slot spans).
  for (void* ptr : single_slot_allocated_memory) {
    root->Free(ptr);
  }

  // Still have some committed empty slot spans.
  // PA_TS_UNCHECKED_READ() is not an issue here, since everything is
  // single-threaded.
  EXPECT_GT(PA_TS_UNCHECKED_READ(root->empty_slot_spans_dirty_bytes_), 0u);
  // But not all, as the cap triggered.
  EXPECT_LT(PA_TS_UNCHECKED_READ(root->empty_slot_spans_dirty_bytes_),
            single_slot_count * single_slot_size);

  // Nothing left after explicit purge.
  root->PurgeMemory(PurgeFlags::kDecommitEmptySlotSpans);
  EXPECT_EQ(PA_TS_UNCHECKED_READ(root->empty_slot_spans_dirty_bytes_), 0u);

  for (void* ptr : allocated_memory) {
    root->Free(ptr);
  }
}

TEST_P(PartitionAllocTest, IncreaseEmptySlotSpanRingSize) {
  std::unique_ptr<PartitionRoot> root = CreateCustomTestRoot(
      GetCommonPartitionOptions(),
      PartitionTestOptions{.uncap_empty_slot_span_memory = true,
                           .set_bucket_distribution = true});

  std::vector<void*> single_slot_allocated_memory;
  constexpr size_t single_slot_count = kDefaultEmptySlotSpanRingSize + 10;
  const size_t single_slot_size = MaxRegularSlotSpanSize() + 1;
  const size_t bucket_size =
      PA_UNSAFE_TODO(root->buckets_[SizeToIndex(single_slot_size)]).slot_size;

  for (size_t i = 0; i < single_slot_count; i++) {
    void* ptr = root->Alloc(single_slot_size);
    single_slot_allocated_memory.push_back(ptr);
  }

  // Free everything at once, creating as many empty slot spans as there are
  // allocations (since they are from single-slot slot spans).
  for (void* ptr : single_slot_allocated_memory) {
    root->Free(ptr);
  }
  single_slot_allocated_memory.clear();

  // Some of the free()-s above overflowed the slot span ring.
  EXPECT_EQ(PA_TS_UNCHECKED_READ(root->empty_slot_spans_dirty_bytes_),
            kDefaultEmptySlotSpanRingSize * bucket_size);

  // Now can cache more slot spans.
  constexpr size_t kLargeEmptySlotSpanRingSize = SlotSpanRingMaxSize::kMedium;
  constexpr int kDirtyBytesShift = 0;
  root->AdjustSlotSpanRing(kLargeEmptySlotSpanRingSize, kDirtyBytesShift);

  constexpr size_t single_slot_large_count = kDefaultEmptySlotSpanRingSize + 10;
  // The assertion following the alloc/free checks that the ring contains the
  // slots spans for the allocations done here. Slot spans that have not yet
  // been added to the ring are added at
  // `PartitionRoot::global_empty_slot_span_ring_index_`. By iterating twice,
  // we ensure the ring contains the allocations here. This is because the
  // first time through the empty slot span may decommit one of the allocations
  // done here, the second time through that won't happen (because
  // `global_empty_slot_span_ring_index_` will have incremented past
  // `kDefaultEmptySlotSpanRingSize`, and the frees in the second iteration
  // won't decommit one of the allocations here).
  for (int x = 0; x < 2; ++x) {
    for (size_t i = 0; i < single_slot_large_count; i++) {
      void* ptr = root->Alloc(single_slot_size);
      single_slot_allocated_memory.push_back(ptr);
    }

    for (void* ptr : single_slot_allocated_memory) {
      root->Free(ptr);
    }
    single_slot_allocated_memory.clear();
  }

  EXPECT_EQ(PA_TS_UNCHECKED_READ(root->empty_slot_spans_dirty_bytes_),
            single_slot_large_count * bucket_size);

  // Constants used here don't work with USE_LARGE_EMPTY_SLOT_SPAN_RING.
#if !PA_BUILDFLAG(USE_LARGE_EMPTY_SLOT_SPAN_RING)
  constexpr size_t single_slot_too_many_count = kMaxEmptySlotSpanRingSize + 10;
  for (size_t i = 0; i < single_slot_too_many_count; i++) {
    void* ptr = root->Alloc(single_slot_size);
    single_slot_allocated_memory.push_back(ptr);
  }

  for (void* ptr : single_slot_allocated_memory) {
    root->Free(ptr);
  }
  single_slot_allocated_memory.clear();

  // Overflow still works.
  EXPECT_EQ(PA_TS_UNCHECKED_READ(root->empty_slot_spans_dirty_bytes_),
            kMaxEmptySlotSpanRingSize * bucket_size);
#endif
}

#if PA_BUILDFLAG(ENABLE_SYSTEM_FREE_FALLBACK) && \
    PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
extern "C" {
void* __real_malloc(size_t);
}  // extern "C"

TEST_P(PartitionAllocTest, HandleMixedAllocations) {
  void* ptr = __real_malloc(12);
  // Should not crash, no test assertion.
  free(ptr);
}
#endif

TEST_P(PartitionAllocTest, SortFreelist) {
  const size_t count = 100;
  const size_t allocation_size = 1;
  void* first_ptr = allocator.root()->Alloc(allocation_size);

  std::vector<void*> allocations;
  for (size_t i = 0; i < count; ++i) {
    allocations.push_back(allocator.root()->Alloc(allocation_size));
  }

  // Shuffle and free memory out of order.
  std::random_device rd;
  std::mt19937 generator(rd());
  std::shuffle(allocations.begin(), allocations.end(), generator);

  // Keep one allocation alive (first_ptr), so that the SlotSpan is not fully
  // empty.
  for (void* ptr : allocations) {
    allocator.root()->Free(ptr);
  }
  allocations.clear();

  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);

  size_t bucket_index =
      SizeToIndex(allocation_size + ExtraAllocSize(allocator));
  auto& bucket = PA_UNSAFE_TODO(allocator.root()->buckets_[bucket_index]);
  EXPECT_TRUE(bucket.active_slot_spans_head->freelist_is_sorted());

  // Can sort again.
  allocator.root()->PurgeMemory(PurgeFlags::kDiscardUnusedSystemPages);
  EXPECT_TRUE(bucket.active_slot_spans_head->freelist_is_sorted());

  for (size_t i = 0; i < count; ++i) {
    allocations.push_back(allocator.root()->Alloc(allocation_size));
    // Allocating keeps the freelist sorted.
    EXPECT_TRUE(bucket.active_slot_spans_head->freelist_is_sorted());
  }

  // Check that it is sorted.
  for (size_t i = 1; i < allocations.size(); i++) {
    EXPECT_LT(UntagPtr(allocations[i - 1]), UntagPtr(allocations[i]));
  }

  for (void* ptr : allocations) {
    allocator.root()->Free(ptr);
    // Free()-ing memory destroys order.  Not looking at the head of the active
    // list, as it is not necessarily the one from which |ptr| came from.
    auto* slot_span = SlotSpan::FromSlotStart(
        SlotStart::Unchecked(ptr).StripTag(), allocator.root());
    EXPECT_FALSE(slot_span->freelist_is_sorted());
  }

  allocator.root()->Free(first_ptr);
}

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && PA_BUILDFLAG(IS_LINUX) && \
    PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
TEST_P(PartitionAllocTest, CrashOnUnknownPointer) {
  int not_a_heap_object = 42;
  EXPECT_DEATH(allocator.root()->Free(&not_a_heap_object), "");
}
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_BUILDFLAG(IS_LINUX) && PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && PA_BUILDFLAG(IS_MAC)

// Adapted from crashpad tests.
class ScopedOpenCLNoOpKernel {
 public:
  ScopedOpenCLNoOpKernel()
      : context_(nullptr),
        program_(nullptr),
        kernel_(nullptr),
        success_(false) {}

  ScopedOpenCLNoOpKernel(const ScopedOpenCLNoOpKernel&) = delete;
  ScopedOpenCLNoOpKernel& operator=(const ScopedOpenCLNoOpKernel&) = delete;

  ~ScopedOpenCLNoOpKernel() {
    if (kernel_) {
      cl_int rv = clReleaseKernel(kernel_);
      EXPECT_EQ(rv, CL_SUCCESS) << "clReleaseKernel";
    }

    if (program_) {
      cl_int rv = clReleaseProgram(program_);
      EXPECT_EQ(rv, CL_SUCCESS) << "clReleaseProgram";
    }

    if (context_) {
      cl_int rv = clReleaseContext(context_);
      EXPECT_EQ(rv, CL_SUCCESS) << "clReleaseContext";
    }
  }

  void SetUp() {
    cl_platform_id platform_id;
    cl_int rv = clGetPlatformIDs(1, &platform_id, nullptr);
    ASSERT_EQ(rv, CL_SUCCESS) << "clGetPlatformIDs";
    cl_device_id device_id;
    rv =
        clGetDeviceIDs(platform_id, CL_DEVICE_TYPE_CPU, 1, &device_id, nullptr);
#if PA_BUILDFLAG(PA_ARCH_CPU_ARM64)
    // CL_DEVICE_TYPE_CPU doesn’t seem to work at all on arm64, meaning that
    // these weird OpenCL modules probably don’t show up there at all. Keep this
    // test even on arm64 in case this ever does start working.
    if (rv == CL_INVALID_VALUE) {
      return;
    }
#endif  // ARCH_CPU_ARM64
    ASSERT_EQ(rv, CL_SUCCESS) << "clGetDeviceIDs";

    context_ = clCreateContext(nullptr, 1, &device_id, nullptr, nullptr, &rv);
    ASSERT_EQ(rv, CL_SUCCESS) << "clCreateContext";

    const char* sources[] = {
        "__kernel void NoOp(void) {barrier(CLK_LOCAL_MEM_FENCE);}",
    };
    const size_t source_lengths[] = {
        strlen(sources[0]),
    };
    static_assert(std::size(sources) == std::size(source_lengths),
                  "arrays must be parallel");

    program_ = clCreateProgramWithSource(context_, std::size(sources), sources,
                                         source_lengths, &rv);
    ASSERT_EQ(rv, CL_SUCCESS) << "clCreateProgramWithSource";

    rv = clBuildProgram(program_, 1, &device_id, "-cl-opt-disable", nullptr,
                        nullptr);
    ASSERT_EQ(rv, CL_SUCCESS) << "clBuildProgram";

    kernel_ = clCreateKernel(program_, "NoOp", &rv);
    ASSERT_EQ(rv, CL_SUCCESS) << "clCreateKernel";

    success_ = true;
  }

  bool success() const { return success_; }

 private:
  cl_context context_;
  cl_program program_;
  cl_kernel kernel_;
  bool success_;
};

// On macOS 10.11, allocations are made with PartitionAlloc, but the pointer
// is incorrectly passed by CoreFoundation to the previous default zone,
// causing crashes. This is intended to detect these issues regressing in future
// versions of macOS.
TEST_P(PartitionAllocTest, OpenCL) {
  ScopedOpenCLNoOpKernel kernel;
  kernel.SetUp();
#if !PA_BUILDFLAG(PA_ARCH_CPU_ARM64)
  ASSERT_TRUE(kernel.success());
#endif
}

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_BUILDFLAG(IS_MAC)

TEST_P(PartitionAllocTest, SmallSlotSpanWaste) {
  for (PartitionRoot::Bucket& bucket :
       base::span(allocator.root()->buckets_)
           // exclude the sentinel bucket
           .first<BucketIndexLookup::kNumBuckets>()) {
    const size_t slot_size = bucket.slot_size;

    size_t small_system_page_count =
        partition_alloc::internal::ComputeSystemPagesPerSlotSpan(
            bucket.slot_size, true);
    size_t small_waste =
        (small_system_page_count * SystemPageSize()) % slot_size;

    EXPECT_LT(small_waste, .05 * SystemPageSize());
    if (slot_size <= MaxRegularSlotSpanSize()) {
      EXPECT_LE(small_system_page_count, MaxSystemPagesPerRegularSlotSpan());
    }
  }
}

TEST_P(PartitionAllocTest, SortActiveSlotSpans) {
  auto run_test = [this](size_t count) {
    PartitionBucket bucket;
    bucket.Init(16);
    bucket.active_slot_spans_head = nullptr;

    std::vector<SlotSpan> slot_spans;
    slot_spans.reserve(count);

    // Add slot spans with random freelist length.
    for (size_t i = 0; i < count; i++) {
      slot_spans.emplace_back(&bucket);
      auto& slot_span = slot_spans.back();
      slot_span.num_unprovisioned_slots =
          partition_alloc::internal::base::RandGenerator(
              bucket.get_slots_per_span() / 2);
      slot_span.num_allocated_slots =
          partition_alloc::internal::base::RandGenerator(
              bucket.get_slots_per_span() - slot_span.num_unprovisioned_slots);
      slot_span.next_slot_span = bucket.active_slot_spans_head;
      bucket.active_slot_spans_head = &slot_span;
    }

    {
      ScopedGuard locker{PartitionRootLock(allocator.root())};
      bucket.SortActiveSlotSpans(allocator.root());
    }

    std::set<const SlotSpan*> seen_slot_spans;
    std::vector<const SlotSpan*> sorted_slot_spans;
    for (auto* slot_span = bucket.active_slot_spans_head; slot_span;
         slot_span = slot_span->next_slot_span) {
      sorted_slot_spans.push_back(slot_span);
      seen_slot_spans.insert(slot_span);
    }

    // None repeated, none missing.
    EXPECT_EQ(seen_slot_spans.size(), sorted_slot_spans.size());
    EXPECT_EQ(seen_slot_spans.size(), slot_spans.size());

    // The first slot spans are sorted.
    size_t sorted_spans_count =
        std::min(PartitionBucket::kMaxSlotSpansToSort, count);
    EXPECT_TRUE(std::is_sorted(sorted_slot_spans.begin(),
                               sorted_slot_spans.begin() + sorted_spans_count,
                               partition_alloc::internal::CompareSlotSpans));

    // Slot spans with no freelist entries are at the end of the sorted run.
    auto has_empty_freelist = [](const SlotSpan* a) {
      return a->GetFreelistLength() == 0;
    };
    auto it = std::find_if(sorted_slot_spans.begin(),
                           sorted_slot_spans.begin() + sorted_spans_count,
                           has_empty_freelist);
    if (it != sorted_slot_spans.end()) {
      EXPECT_TRUE(std::all_of(it,
                              sorted_slot_spans.begin() + sorted_spans_count,
                              has_empty_freelist));
    }
  };

  // Everything is sorted.
  run_test(PartitionBucket::kMaxSlotSpansToSort / 2);
  // Only the first slot spans are sorted.
  run_test(PartitionBucket::kMaxSlotSpansToSort * 2);

  // Corner cases.
  run_test(0);
  run_test(1);
}

#if PA_BUILDFLAG(USE_LARGE_EMPTY_SLOT_SPAN_RING)
TEST_P(PartitionAllocTest, GlobalEmptySlotSpanRingIndexResets) {
  // Switch to the larger slot span size, and set the
  // global_empty_slot_span_ring_index_ to one less than max.
  constexpr int16_t kLargeRingSize = SlotSpanRingMaxSize::kLarge;
  constexpr int kLargeDirtyBytesShift = 2;
  allocator.root()->AdjustSlotSpanRing(kLargeRingSize, kLargeDirtyBytesShift);
  allocator.root()->SetGlobalEmptySlotSpanRingIndexForTesting(
      internal::kMaxEmptySlotSpanRingSize - 1);

  // Switch to the smaller size, allocate, free, and clear the empty cache.
  constexpr int16_t kSmallRingSize = SlotSpanRingMaxSize::kMedium;
  constexpr int kSmallirtyBytesShift = 3;
  allocator.root()->AdjustSlotSpanRing(kSmallRingSize, kSmallirtyBytesShift);
  void* ptr = allocator.root()->Alloc(kTestAllocSize, type_name);
  allocator.root()->Free(ptr);
  ClearEmptySlotSpanCache();

  // This should result in 0 empty_slot_span_dirty_bytes, and more importantly,
  // not crash.
  EXPECT_EQ(0u, PA_TS_UNCHECKED_READ(
                    allocator.root()->empty_slot_spans_dirty_bytes_));
}
#endif

TEST_P(PartitionAllocTest, FastReclaim) {
  static base::TimeTicks now = base::TimeTicks();
  // Advances times by the same amount every time.
  allocator.root()->now_maybe_overridden_for_testing_ = [] {
    now += PartitionRoot::kMaxPurgeDuration / 10;
    return now;
  };

  PurgeState purge_state;

  constexpr int kFlags = PurgeFlags::kDecommitEmptySlotSpans |
                         PurgeFlags::kDiscardUnusedSystemPages;
  allocator.root()->PurgeMemory(kFlags, purge_state);
  ASSERT_GT(now, base::TimeTicks());
  // Here and below, using PA_TS_UNCHECKED_READ since the root is not used
  // conccurently.
  //
  // Went around all buckets_.
  EXPECT_EQ(purge_state.next_bucket_index, 0u);

  allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                purge_state);
  // Ran out of time.
  unsigned int next_bucket = purge_state.next_bucket_index;
  EXPECT_NE(next_bucket, 0u);
  allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                purge_state);
  // Make some progress, but not through all buckets_ yet.
  EXPECT_GT(purge_state.next_bucket_index, next_bucket);

  allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                purge_state);
  // Ran out of time.
  EXPECT_NE(purge_state.next_bucket_index, 0u);

  // But eventually we make it through all buckets_.
  while (purge_state.next_bucket_index != 0) {
    allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                  purge_state);
  }
  // No expectation, test will time out if it's incorrect.

  allocator.root()->now_maybe_overridden_for_testing_ = base::TimeTicks::Now;
}

TEST_P(PartitionAllocTest, FastReclaimEventuallyLooksAtAllBuckets) {
  static base::TimeTicks now = base::TimeTicks();
  // Advances times by the same amount every time.
  allocator.root()->now_maybe_overridden_for_testing_ = [] {
    now += PartitionRoot::kMaxPurgeDuration / 10;
    return now;
  };

  PurgeState purge_state;

  constexpr int kFlags = PurgeFlags::kDecommitEmptySlotSpans |
                         PurgeFlags::kDiscardUnusedSystemPages;
  allocator.root()->PurgeMemory(kFlags, purge_state);
  ASSERT_GT(now, base::TimeTicks());
  // Went around all buckets_, generation is incremented.
  EXPECT_EQ(purge_state.next_bucket_index, 0u);
  EXPECT_EQ(purge_state.generation, 1u);

  allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                purge_state);
  // Ran out of time.
  unsigned int next_bucket = purge_state.next_bucket_index;
  EXPECT_NE(next_bucket, 0u);
  allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                purge_state);
  // Make some progress, but not through all buckets_ yet.
  EXPECT_GT(purge_state.next_bucket_index, next_bucket);
  EXPECT_EQ(purge_state.generation, 1u);

  allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                purge_state);
  // Ran out of time.
  EXPECT_NE(purge_state.next_bucket_index, 0u);

  // But eventually we make it through all generations.
  while (purge_state.generation != 0) {
    allocator.root()->PurgeMemory(kFlags | PurgeFlags::kLimitDuration,
                                  purge_state);
  }
  EXPECT_EQ(purge_state.next_bucket_index, 0u);

  allocator.root()->now_maybe_overridden_for_testing_ = base::TimeTicks::Now;
}

// This test makes sure it's safe to switch to the denser bucket distribution
// at runtime. This is intended to happen once, near the start of Chrome,
// once we have enabled features.
TEST_P(PartitionAllocTest, SwitchBucketDistributionBeforeAlloc) {
  PartitionRoot* root = allocator.root();

  root->SwitchToDenserBucketDistribution();
  constexpr size_t n = (1 << 12) * 15 / 8;
  EXPECT_NE(BucketIndexLookup::GetIndexForDenserBuckets(n),
            BucketIndexLookup::GetIndexForNeutralBuckets(n));

  void* ptr = root->Alloc(n);

  root->ResetBucketDistributionForTesting();

  root->Free(ptr);
}

// This test makes sure it's safe to switch to the denser bucket distribution
// at runtime. This is intended to happen once, near the start of Chrome,
// once we have enabled features.
TEST_P(PartitionAllocTest, SwitchBucketDistributionAfterAlloc) {
  constexpr size_t n = (1 << 12) * 15 / 8;
  EXPECT_NE(BucketIndexLookup::GetIndexForDenserBuckets(n),
            BucketIndexLookup::GetIndexForNeutralBuckets(n));

  PartitionRoot* root = allocator.root();
  void* ptr = root->Alloc(n);

  root->SwitchToDenserBucketDistribution();

  void* ptr2 = root->Alloc(n);

  root->Free(ptr2);
  root->Free(ptr);
}

#if PA_BUILDFLAG(ENABLE_AUTO_PARTITIONING)
TEST_P(PartitionAllocTest, MultipleThreadCachePerThread) {
  // Use thread cache indices which are not used by default partitions.
  constexpr size_t index1 = kNumPartitions;
  constexpr size_t index2 = kNumPartitions + 1;
  static_assert(index1 < internal::kMaxThreadCacheIndex);
  static_assert(index2 < internal::kMaxThreadCacheIndex);
  ASSERT_FALSE(ThreadCache::IsValid(ThreadCache::Get(index1)));
  ASSERT_FALSE(ThreadCache::IsValid(ThreadCache::Get(index2)));
  auto root1 = CreateCustomTestRootWithThreadCache(GetCommonPartitionOptions(),
                                                   {}, index1);
  auto root2 = CreateCustomTestRootWithThreadCache(GetCommonPartitionOptions(),
                                                   {}, index2);
  auto* ptr1 = root1->Alloc(kTestAllocSize);
  auto* ptr2 = root2->Alloc(kTestAllocSize);
  root1->Free(ptr1);
  root2->Free(ptr2);

  ThreadCache* tcache1 = ThreadCache::Get(index1);
  ThreadCache* tcache2 = ThreadCache::Get(index2);
  EXPECT_NE(tcache1, tcache2);
  size_t bucket_index =
      SizeToIndex(kTestAllocSize + kExtraAllocSizeWithoutMetadata);
  size_t pos1, pos2;
  EXPECT_TRUE(tcache1->IsInFreelist(SlotStart::Unchecked(ptr1).StripTag(),
                                    bucket_index, pos1));
  EXPECT_EQ(pos1, 0u);
  EXPECT_TRUE(tcache2->IsInFreelist(SlotStart::Unchecked(ptr2).StripTag(),
                                    bucket_index, pos2));
  EXPECT_EQ(pos2, 0u);
}
#endif  // PA_BUILDFLAG(ENABLE_AUTO_PARTITIONING)

// Documentation tests demonstrating the behavior of `IsExtentOutOfBounds()`.
// This test passes if it doesn't crash.
TEST_P(PartitionAllocTest, BoundsChecksDontCrash) {
  EXPECT_FALSE(IsExtentOutOfBounds(static_cast<const void*>(nullptr), 1024u,
                                   sizeof(char)));

  void* object = allocator.root()->Alloc(32u);
  EXPECT_FALSE(IsExtentOutOfBounds(object, 0u, sizeof(char)));
  allocator.root()->Free(object);
}

#if PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)

TEST_P(PartitionAllocTest, RequestedSizeChangesOnReallocForNormalBuckets) {
  // The requested size is stored inside the `InSlotMetadata`, which is
  // not present if BackupRefPtr is not enabled.
  if (!allocator.root()->brp_enabled()) {
    return;
  }

  // 2049 and 2050 are chosen since powers of two (e.g. 2048) are
  // usually also slot sizes.
  //
  // Note that without PartitionAlloc extras, 2048 and 2049 would lie in
  // different buckets.
  ASSERT_EQ(SizeToBucketSize(2049u), SizeToBucketSize(2050u));

  void* object = allocator.root()->Alloc(2049u);

  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(object);
  EXPECT_EQ(in_slot_metadata->requested_size(), 2049u);

  void* new_object = allocator.root()->Realloc(object, 2050u, type_name);
  ASSERT_EQ(new_object, object);

  in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(object);
  EXPECT_EQ(in_slot_metadata->requested_size(), 2050u);

  allocator.root()->Free(object);
}

TEST_P(PartitionAllocTest, RequestedSizeChangesOnReallocForDirectMap) {
  // The requested size is stored inside the `InSlotMetadata`, which is
  // not present if BackupRefPtr is not enabled.
  if (!allocator.root()->brp_enabled()) {
    return;
  }

  const size_t kArbitraryDirectMapSize = kMinDirectMappedDownsize + 5u;
  void* object = allocator.root()->Alloc(kArbitraryDirectMapSize);

  auto* in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(object);
  EXPECT_EQ(in_slot_metadata->requested_size(), kArbitraryDirectMapSize);

  void* new_object =
      allocator.root()->Realloc(object, kArbitraryDirectMapSize - 1, type_name);
  ASSERT_EQ(new_object, object);

  in_slot_metadata =
      allocator.root()->InSlotMetadataPointerFromObjectForTesting(object);
  EXPECT_EQ(in_slot_metadata->requested_size(), kArbitraryDirectMapSize - 1);

  allocator.root()->Free(object);
}

#endif  // PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)

#if PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)

TEST_P(PartitionAllocTest, SlotHasOrHasntSmuggledSize) {
  // The bit denoting smuggled size presence is stored inside the
  // `InSlotMetadata`, which is not present if BackupRefPtr is not
  // enabled.
  if (!allocator.root()->brp_enabled()) {
    GTEST_SKIP();
  }

  // Arbitrarily target slot size 320. This won't fit Checked Span's
  // smuggled size.
  const size_t slot_size_320 = 320u - ExtraAllocSize(allocator);

  // If the usable size fills the slot, by definition we cannot smuggle
  // the size.
  ASSERT_EQ(
      slot_size_320,
      allocator.root()->AllocationCapacityFromRequestedSize(slot_size_320));

  // This should also target slot size 320 (see `buckets.md`). This
  // _will_ fit Checked Span's smuggled size.
  const size_t also_slot_size_320 =
      slot_size_320 - sizeof(internal::CheckedSpanSmuggledRequestedSize);
  ASSERT_EQ(SizeToIndex(slot_size_320), SizeToIndex(also_slot_size_320));

  void* hasnt_smuggled_size = allocator.root()->Alloc(slot_size_320);
  EXPECT_FALSE(
      allocator.root()
          ->InSlotMetadataPointerFromObjectForTesting(hasnt_smuggled_size)
          ->IsSmuggledSizeAvailable());

  void* has_smuggled_size = allocator.root()->Alloc(also_slot_size_320);
  EXPECT_TRUE(allocator.root()
                  ->InSlotMetadataPointerFromObjectForTesting(has_smuggled_size)
                  ->IsSmuggledSizeAvailable());

  // The external-friendly `GetUsableSize()` will show a usable size
  // discrepancy, despite both allocations targeting the same slot size.
  EXPECT_EQ(PartitionRoot::GetExternalUsableSize(hasnt_smuggled_size),
            PartitionRoot::GetExternalUsableSize(has_smuggled_size) +
                sizeof(internal::CheckedSpanSmuggledRequestedSize));

  const auto* slot_span_without_smuggled_size =
      SlotSpanMetadata::FromObjectInnerPtr(hasnt_smuggled_size,
                                           allocator.root());
  const auto* slot_span_with_smuggled_size =
      SlotSpanMetadata::FromObjectInnerPtr(has_smuggled_size, allocator.root());
  // The internal `GetSlotUsableSize()`s must report the same size,
  // ignoring the smuggled size.
  EXPECT_EQ(
      allocator.root()->GetSlotUsableSize(slot_span_without_smuggled_size),
      allocator.root()->GetSlotUsableSize(slot_span_with_smuggled_size));

  // As above, but calling the overrides with `BucketSizeDetails`.
  EXPECT_EQ(allocator.root()->GetSlotUsableSize(
                allocator.root()->SizeToBucketSizeDetails(
                    slot_size_320, slot_span_without_smuggled_size),
                slot_span_without_smuggled_size),
            allocator.root()->GetSlotUsableSize(
                allocator.root()->SizeToBucketSizeDetails(
                    also_slot_size_320, slot_span_with_smuggled_size),
                slot_span_with_smuggled_size));

  allocator.root()->Free(hasnt_smuggled_size);
  allocator.root()->Free(has_smuggled_size);
}

#endif  // PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)

TEST_P(PartitionAllocTest, GetRootFromAddressDirectMap) {
  void* normal = allocator.root()->Alloc(64, type_name);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(normal), allocator.root());

  constexpr size_t kDirectSize = BucketIndexLookup::kMaxBucketSize + 1;
  void* direct = allocator.root()->Alloc(kDirectSize, type_name);
  EXPECT_EQ(PartitionRoot::GetRootFromAddress(direct), allocator.root());

  allocator.root()->Free(direct);
  allocator.root()->Free(normal);
}

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
// Guards against reintroducing memory tag loads (`LoadTagFromMemory()` / `LDG`)
// on the allocation, deallocation, in-place realloc, and scheduler-loop
// quarantine paths.
TEST_P(PartitionAllocTest, ZeroTagLoadsOnAllocFreeQuarantineAndRealloc) {
  PartitionRoot* root = allocator.root();

  // 1. Cold normal-bucket allocation (provisions a new slot span) + Free +
  //    warm freelist allocation + in-place Realloc.
  tagging::ResetTagLoadCountForTesting();
  void* first = root->Alloc(64, type_name);
  void* second = root->Alloc(64, type_name);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  root->Free(second);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  second = root->Alloc(64, type_name);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  second = root->Realloc(second, 48, type_name);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  // 2. Direct-mapped allocation + in-place Realloc + Free.
  constexpr size_t kDirectSize = kMinDirectMappedDownsize + 64u;
  void* direct = root->Alloc(kDirectSize, type_name);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());
  direct = root->Realloc(direct, kDirectSize - 16u, type_name);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());
  root->Free(direct);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  // 3. SchedulerLoopQuarantine: quarantine enough slots (> kQueueSize == 16)
  //    to exercise both `Quarantine()` and batched `Purge()`.
  std::array<void*, 24> quarantined{};
  for (void*& slot : quarantined) {
    slot = root->Alloc(64, type_name);
  }
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  for (void* slot : quarantined) {
    root->Free<FreeFlags::kSchedulerLoopQuarantine>(slot);
  }
  root->scheduler_loop_quarantine_.Purge();
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());

  // 4. Positive control: `InSlotMetadataPointerLoadingTag()` on a
  //    non-page-aligned BRP slot must increment the `LoadTagFromMemory()`
  //    counter.
  void* third = root->Alloc(64, type_name);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (root->brp_enabled()) {
    void* non_page_aligned = (SlotStart::Unchecked(first).StripTag().value() &
                              SystemPageOffsetMask()) != 0
                                 ? first
                                 : third;
    ASSERT_NE(0u, SlotStart::Unchecked(non_page_aligned).StripTag().value() &
                      SystemPageOffsetMask());
    const size_t slot_size = root->GetSlotSizeForTesting(non_page_aligned);
    std::ignore = internal::InSlotMetadataPointerLoadingTag(
        SlotStart::Unchecked(non_page_aligned).StripTag(), slot_size);
    EXPECT_EQ(1u, tagging::GetTagLoadCountForTesting());
  }
#endif

  tagging::ResetTagLoadCountForTesting();
  root->Free(third);
  root->Free(second);
  root->Free(first);
  EXPECT_EQ(0u, tagging::GetTagLoadCountForTesting());
}
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_USE_DEATH_TESTS()
// Verifies that `Free()` checks the caller's pointer tag against tag RAM before
// `STG` overwrites the slot's tag — both on system-page-aligned slots (whose
// `InSlotMetadata` lives in the untagged out-of-line `InSlotMetadataTable`) and
// on non-page-aligned slots.
TEST_P(PartitionAllocDeathTest, FreeChecksCallerTagOnReallocatedSlot) {
  PartitionOptions opts = GetCommonPartitionOptions();
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  opts.backup_ref_ptr = PartitionOptions::kEnabled;
#endif
  opts.memory_tagging = {
      .enabled = PartitionOptions::kEnabled,
  };
  // Disable partition cookies so `PartitionCookieCheckValue()` does not
  // dereference the slot before `RetagSlotIfNeeded()` in DCHECK builds.
  opts.use_cookie_if_supported = PartitionOptions::kDisabled;
  std::unique_ptr<PartitionRoot> root =
      CreateCustomTestRoot(opts, {.set_bucket_distribution = true});
  if (!root->IsMemoryTaggingEnabled()) {
    GTEST_SKIP();
  }

  const auto original_mode = internal::GetMemoryTaggingModeForCurrentThread();
  if (original_mode != TagViolationReportingMode::kSynchronous) {
    ChangeMemoryTaggingModeForCurrentThread(
        TagViolationReportingMode::kSynchronous);
  }

  void* page_aligned = nullptr;
  void* non_page_aligned = nullptr;
  std::vector<void*> held;
  const size_t max_attempts = SystemPageSize() / 64 + 4;
  for (size_t i = 0; i < max_attempts && (!page_aligned || !non_page_aligned);
       ++i) {
    void* ptr = root->Alloc(64, type_name);
    const uintptr_t slot_addr = SlotStart::Unchecked(ptr).StripTag().value();
    if ((slot_addr & SystemPageOffsetMask()) == 0 && !page_aligned) {
      page_aligned = ptr;
    } else if ((slot_addr & SystemPageOffsetMask()) != 0 && !non_page_aligned) {
      non_page_aligned = ptr;
    } else {
      held.push_back(ptr);
    }
  }
  ASSERT_NE(nullptr, page_aligned);
  ASSERT_NE(nullptr, non_page_aligned);

  // 1. Page-aligned slot (out-of-line `InSlotMetadataTable`): relies on the
  //    probe-load in `RetagSlotIfNeeded()` to fault before `STG`. Keep
  //    `non_page_aligned` allocated so the slot span stays non-empty and LIFO.
  root->Free(page_aligned);
  void* live_page_aligned = root->Alloc(64, type_name);
  ASSERT_EQ(UntagPtr(page_aligned), UntagPtr(live_page_aligned));
  ASSERT_NE(tagging::ExtractTag(page_aligned),
            tagging::ExtractTag(live_page_aligned));
  EXPECT_DEATH(root->Free(page_aligned), "");

  // 2. Non-page-aligned slot (in-slot `InSlotMetadata`).
  root->Free(non_page_aligned);
  void* live_non_page_aligned = root->Alloc(64, type_name);
  ASSERT_EQ(UntagPtr(non_page_aligned), UntagPtr(live_non_page_aligned));
  ASSERT_NE(tagging::ExtractTag(non_page_aligned),
            tagging::ExtractTag(live_non_page_aligned));
  EXPECT_DEATH(root->Free(non_page_aligned), "");

  root->Free(live_non_page_aligned);
  root->Free(live_page_aligned);
  for (void* ptr : held) {
    root->Free(ptr);
  }
  ChangeMemoryTaggingModeForCurrentThread(original_mode);
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_USE_DEATH_TESTS()
}  // namespace partition_alloc::internal

#endif  // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
