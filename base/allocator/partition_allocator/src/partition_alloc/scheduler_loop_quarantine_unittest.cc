// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#include "partition_alloc/scheduler_loop_quarantine_impl.h"
// clang-format on

#include <array>
#include <concepts>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/extended_api.h"
#include "partition_alloc/internal/partition_root_internal.h"
#include "partition_alloc/partition_alloc_base/check.h"
#include "partition_alloc/partition_alloc_for_testing.h"
#include "partition_alloc/partition_page.h"
#include "partition_alloc/partition_stats.h"
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#include "partition_alloc/slot_start.h"
#include "partition_alloc/thread_cache.h"
#include "testing/gtest/include/gtest/gtest.h"

#if PA_BUILDFLAG(IS_POSIX)
#include "partition_alloc/scheduler_loop_quarantine_hookable_for_testing.h"
#endif  // PA_BUILDFLAG(IS_POSIX)

namespace partition_alloc {

namespace {

// Note: Used to extract `Trait` type from `template class
// ScheulerLoopQuarantineBranch`.
// e.g. `typename ExtractTrait<GlobalSchedulerLoopQuarantineBranch>::TraitType`
// is `internal::PartitionAllocQuarantineBranchTraits`.
template <typename>
struct ExtractTrait;
template <bool thread_bound,
          internal::QuarantineTarget quarantine_target,
          typename Trait>
struct ExtractTrait<internal::SchedulerLoopQuarantineBranch<thread_bound,
                                                            quarantine_target,
                                                            Trait>> {
  using TraitType = Trait;
};

}  // namespace

#if !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

namespace {

template <typename BranchImpl>
BranchImpl* GetBranchFromAllocatorRoot(PartitionRoot* root);

template <>
internal::GlobalSchedulerLoopQuarantineBranch*
GetBranchFromAllocatorRoot<internal::GlobalSchedulerLoopQuarantineBranch>(
    PartitionRoot* root) {
  return &root->scheduler_loop_quarantine_;
}

template <>
internal::SanitizedObjectSchedulerLoopQuarantineBranch*
GetBranchFromAllocatorRoot<
    internal::SanitizedObjectSchedulerLoopQuarantineBranch>(
    PartitionRoot* root) {
  return &root->scheduler_loop_quarantine_for_sanitized_object_;
}

template <>
internal::ThreadBoundSchedulerLoopQuarantineBranch*
GetBranchFromAllocatorRoot<internal::ThreadBoundSchedulerLoopQuarantineBranch>(
    PartitionRoot* root) {
  PA_CHECK(root->settings_.with_thread_cache);
  PA_CHECK(root->settings_.thread_cache_index == 0);
  internal::ThreadCache* tcache = root->thread_cache_for_testing();
  PA_CHECK(internal::ThreadCache::IsValid(tcache));
  return &tcache->GetSchedulerLoopQuarantineBranch();
}

template <typename Trait>
Trait::QuarantineUnit ToQuarantineUnit(PartitionRoot* root, void* object);

template <>
internal::PartitionAllocQuarantineTraits::QuarantineUnit
ToQuarantineUnit<internal::PartitionAllocQuarantineTraits>(PartitionRoot* root,
                                                           void* object) {
  SlotStart slot_start = SlotStart::Unchecked(object);
  auto* slot_span =
      internal::SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root);
  auto size_details = root->SlotSpanToBucketSizeDetails(slot_span);
  return {slot_start, slot_span, size_details};
}

#if PA_BUILDFLAG(IS_POSIX)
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
#endif  // PA_BUILDFLAG(IS_POSIX)

template <typename Trait>
size_t GetObjectSizeFromRoot(PartitionRoot* root, void* object);

template <>
size_t GetObjectSizeFromRoot<internal::PartitionAllocQuarantineTraits>(
    PartitionRoot* root,
    void* object) {
  SlotStart slot_start = SlotStart::Unchecked(object);
  auto* entry_slot_span =
      internal::SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root);
  return entry_slot_span->bucket->slot_size;
}

#if PA_BUILDFLAG(IS_POSIX)
template <>
size_t GetObjectSizeFromRoot<internal::HookableQuarantineTraits>(
    PartitionRoot* root,
    void* object) {
  SlotStart slot_start = SlotStart::Unchecked(object);
  auto* entry_slot_span =
      internal::SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root);
  return root->GetSlotUsableSize(entry_slot_span);
}
#endif  // PA_BUILDFLAG(IS_POSIX)

using QuarantineConfig = internal::SchedulerLoopQuarantineConfig;

template <typename Param>
class SchedulerLoopQuarantineTest : public testing::Test {
 public:
  using QuarantineBranch = Param::BranchImpl;
  using QuarantineBranchTrait =
      typename ExtractTrait<typename Param::BranchImpl>::TraitType;
  using QuarantineRoot =
      internal::SchedulerLoopQuarantineRoot<QuarantineBranchTrait>;
  using QuarantineUnit = QuarantineBranchTrait::QuarantineUnit;
  using Allocator = QuarantineBranchTrait::Allocator;

 protected:
  constexpr QuarantineConfig GetConfig() { return Param::kConfig; }

  void SetUp() override {
    allocator_ =
        std::make_unique<PartitionAllocatorForTesting>(PartitionOptions{});
    root_.emplace(allocator_->root());
    if constexpr (QuarantineBranch::kThreadBound) {
      scoped_tcache_swap_.emplace(allocator_->root());
    }
#if PA_BUILDFLAG(IS_POSIX)
    if constexpr (std::same_as<QuarantineBranchTrait,
                               internal::HookableQuarantineTraits>) {
      hookable_scope_ =
          std::make_unique<ScopedHookableSchedulerLoopQuarantine>(*root_);
      branch_ = hookable_scope_->GetQuarantineBranch();
    } else {
      branch_ =
          GetBranchFromAllocatorRoot<QuarantineBranch>(allocator_->root());
    }
#else
    branch_ = GetBranchFromAllocatorRoot<QuarantineBranch>(allocator_->root());
#endif  // PA_BUILDFLAG(IS_POSIX)

    branch_->Configure(*root_, GetConfig());

    auto stats = GetStats();
    ASSERT_EQ(0u, stats.size_in_bytes);
    ASSERT_EQ(0u, stats.count);
    ASSERT_EQ(0u, stats.cumulative_size_in_bytes);
    ASSERT_EQ(0u, stats.cumulative_count);
  }

  void TearDown() override {
    branch_->Purge();
    branch_ = nullptr;
#if PA_BUILDFLAG(IS_POSIX)
    hookable_scope_.reset();
#endif  // PA_BUILDFLAG(IS_POSIX)
    root_.reset();
    scoped_tcache_swap_.reset();
    allocator_ = nullptr;
  }

  PartitionRoot* GetPartitionRoot() const { return allocator_->root(); }

  QuarantineRoot* GetQuarantineRoot() { return &root_.value(); }
  QuarantineBranch* GetQuarantineBranch() { return branch_; }

  void Quarantine(void* object) {
    GetQuarantineBranch()->Quarantine(
        ToQuarantineUnit<QuarantineBranchTrait>(GetPartitionRoot(), object));
  }

  size_t GetObjectSize(void* object) {
    return GetObjectSizeFromRoot<QuarantineBranchTrait>(GetPartitionRoot(),
                                                        object);
  }

  // Returns up-to-date stats.
  SchedulerLoopQuarantineStats GetStats() {
    branch_->PublishStatsForTesting();
    return GetPublishedStats();
  }

  // Returns the stats as currently published by the branch.
  SchedulerLoopQuarantineStats GetPublishedStats() const {
    SchedulerLoopQuarantineStats stats{};
    root_->AccumulateStats(stats);
    return stats;
  }

#if PA_BUILDFLAG(IS_POSIX)
  std::unique_ptr<ScopedHookableSchedulerLoopQuarantine> hookable_scope_;
#endif  // PA_BUILDFLAG(IS_POSIX)

  std::unique_ptr<PartitionAllocatorForTesting> allocator_;
  std::optional<QuarantineRoot> root_;
  QuarantineBranch* branch_;
  std::optional<internal::ThreadCacheProcessScopeForTesting>
      scoped_tcache_swap_;
};

struct SchedulerLoopQuarantineTestParamGlobalSmall {
  using BranchImpl = internal::GlobalSchedulerLoopQuarantineBranch;
  constexpr static QuarantineConfig kConfig = {
      .branch_capacity_in_bytes = 256,
      .enable_quarantine = true,
      .max_quarantine_size = 1024,
  };
};
struct SchedulerLoopQuarantineTestParamGlobalLarge {
  using BranchImpl = internal::GlobalSchedulerLoopQuarantineBranch;
  constexpr static QuarantineConfig kConfig = {
      .branch_capacity_in_bytes = 2048,
      .enable_quarantine = true,
      .max_quarantine_size = 1024,
  };
};
struct SchedulerLoopQuarantineTestParamSanitizedObjectSmall {
  using BranchImpl = internal::SanitizedObjectSchedulerLoopQuarantineBranch;
  constexpr static QuarantineConfig kConfig = {
      .branch_capacity_in_bytes = 256,
      .enable_quarantine = true,
      .max_quarantine_size = 1024,
  };
};
struct SchedulerLoopQuarantineTestParamSanitizedObjectLarge {
  using BranchImpl = internal::SanitizedObjectSchedulerLoopQuarantineBranch;
  constexpr static QuarantineConfig kConfig = {
      .branch_capacity_in_bytes = 2048,
      .enable_quarantine = true,
      .max_quarantine_size = 1024,
  };
};
struct SchedulerLoopQuarantineTestParamThreadBound {
  using BranchImpl = internal::ThreadBoundSchedulerLoopQuarantineBranch;
  constexpr static QuarantineConfig kConfig = {
      .enable_quarantine = true,
      .max_quarantine_size = 1024,
  };
};
#if PA_BUILDFLAG(IS_POSIX)
struct HookableSchedulerLoopQuarantineTestParamThreadBound {
  using BranchImpl = HookableSchedulerLoopQuarantineBranch<true>;
  constexpr static QuarantineConfig kConfig = {
      .enable_quarantine = true,
      .max_quarantine_size = 1024,
  };
};
#endif  // PA_BUILDFLAG(IS_POSIX)

using SchedulerLoopQuarantineTestParams =
    ::testing::Types<SchedulerLoopQuarantineTestParamGlobalSmall,
                     SchedulerLoopQuarantineTestParamGlobalLarge,
                     SchedulerLoopQuarantineTestParamSanitizedObjectSmall,
                     SchedulerLoopQuarantineTestParamSanitizedObjectLarge,
                     SchedulerLoopQuarantineTestParamThreadBound
#if PA_BUILDFLAG(IS_POSIX)
                     ,
                     HookableSchedulerLoopQuarantineTestParamThreadBound
#endif  // PA_BUILDFLAG(IS_POSIX)
                     >;
TYPED_TEST_SUITE(SchedulerLoopQuarantineTest,
                 SchedulerLoopQuarantineTestParams);

template <typename Param>
class CapacityLimitedSchedulerLoopQuarantineTest
    : public SchedulerLoopQuarantineTest<Param> {};

using CapacityLimitedSchedulerLoopQuarantineTestParams =
    ::testing::Types<SchedulerLoopQuarantineTestParamGlobalSmall,
                     SchedulerLoopQuarantineTestParamGlobalLarge,
                     SchedulerLoopQuarantineTestParamSanitizedObjectSmall,
                     SchedulerLoopQuarantineTestParamSanitizedObjectLarge>;
TYPED_TEST_SUITE(CapacityLimitedSchedulerLoopQuarantineTest,
                 CapacityLimitedSchedulerLoopQuarantineTestParams);

template <typename Param>
class ThreadBoundSchedulerLoopQuarantineTest
    : public SchedulerLoopQuarantineTest<Param> {};

using ThreadBoundSchedulerLoopQuarantineTestParams =
    ::testing::Types<SchedulerLoopQuarantineTestParamThreadBound
#if PA_BUILDFLAG(IS_POSIX)
                     ,
                     HookableSchedulerLoopQuarantineTestParamThreadBound
#endif  // PA_BUILDFLAG(IS_POSIX)
                     >;
TYPED_TEST_SUITE(ThreadBoundSchedulerLoopQuarantineTest,
                 ThreadBoundSchedulerLoopQuarantineTestParams);

TYPED_TEST(CapacityLimitedSchedulerLoopQuarantineTest, Basic) {
  constexpr size_t kObjectSize = 1;

  const size_t capacity_in_bytes =
      this->GetQuarantineBranch()->GetCapacityInBytes();

  constexpr size_t kCount = 100;
  for (size_t i = 1; i <= kCount; i++) {
    void* object = this->GetPartitionRoot()->Alloc(kObjectSize);
    const size_t size = this->GetObjectSize(object);
    const size_t max_count = capacity_in_bytes / size;

    this->Quarantine(object);
    ASSERT_TRUE(this->GetQuarantineBranch()->IsQuarantinedForTesting(object));

    const auto expected_count = std::min(i, max_count);
    auto stats = this->GetStats();
    ASSERT_EQ(expected_count * size, stats.size_in_bytes);
    ASSERT_EQ(expected_count, stats.count);
    ASSERT_EQ(i * size, stats.cumulative_size_in_bytes);
    ASSERT_EQ(i, stats.cumulative_count);
  }
}

TYPED_TEST(CapacityLimitedSchedulerLoopQuarantineTest, PurgeHeadroom) {
  constexpr size_t kHeadroomPercent = 40;
  QuarantineConfig config = this->GetConfig();
  config.purge_headroom_percent = kHeadroomPercent;
  this->GetQuarantineBranch()->Configure(*this->GetQuarantineRoot(), config);

  const size_t capacity_in_bytes =
      this->GetQuarantineBranch()->GetCapacityInBytes();
  const size_t headroom_in_bytes = capacity_in_bytes / 100 * kHeadroomPercent;

  void* object = this->GetPartitionRoot()->Alloc(1);
  const size_t size = this->GetObjectSize(object);
  ASSERT_GT(headroom_in_bytes, 2 * size);

  // Fill the branch, without purging.
  const size_t max_count = capacity_in_bytes / size;
  for (size_t i = 0; i < max_count; i++) {
    this->Quarantine(object);
    object = this->GetPartitionRoot()->Alloc(1);
  }
  EXPECT_EQ(max_count, this->GetStats().count);

  // The branch is full: quarantining another entry dequarantines enough
  // entries to make room for `headroom_in_bytes` more bytes.
  this->Quarantine(object);
  auto stats = this->GetStats();
  EXPECT_LE(stats.size_in_bytes, capacity_in_bytes - headroom_in_bytes);
  EXPECT_GT(stats.size_in_bytes, capacity_in_bytes - headroom_in_bytes - size);

  // Subsequent entries fit without dequarantining anything.
  const size_t count_after_purge = stats.count;
  const size_t room_count = (capacity_in_bytes - stats.size_in_bytes) / size;
  for (size_t i = 1; i <= room_count; i++) {
    this->Quarantine(this->GetPartitionRoot()->Alloc(1));
    EXPECT_EQ(count_after_purge + i, this->GetStats().count);
  }
}

TYPED_TEST(SchedulerLoopQuarantineTest, StatsArePublishedOnPurge) {
  constexpr size_t kCount = 10;
  size_t total_size = 0;
  for (size_t i = 0; i < kCount; i++) {
    void* object = this->GetPartitionRoot()->Alloc(1);
    total_size += this->GetObjectSize(object);
    this->Quarantine(object);
  }

  this->GetQuarantineBranch()->Purge();

  auto stats = this->GetPublishedStats();
  EXPECT_EQ(0u, stats.size_in_bytes);
  EXPECT_EQ(0u, stats.count);
  EXPECT_EQ(total_size, stats.cumulative_size_in_bytes);
  EXPECT_EQ(kCount, stats.cumulative_count);
}

TYPED_TEST(SchedulerLoopQuarantineTest, StatsArePublishedPeriodically) {
  constexpr size_t kCount = 1000;
  for (size_t i = 0; i < kCount; i++) {
    this->Quarantine(this->GetPartitionRoot()->Alloc(1));
  }

  // Without a purge, the published stats lag behind by a bounded number of
  // entries.
  constexpr size_t kMaxLag = 64;
  auto stats = this->GetPublishedStats();
  EXPECT_LE(stats.cumulative_count, kCount);
  EXPECT_GE(stats.cumulative_count, kCount - kMaxLag);
}

TYPED_TEST(SchedulerLoopQuarantineTest, TooLargeAllocation) {
  const size_t kThreshold =
      std::min(this->GetConfig().max_quarantine_size,
               this->GetQuarantineBranch()->GetCapacityInBytes());

  void* object = this->GetPartitionRoot()->Alloc(kThreshold + 1);
  size_t size = this->GetObjectSize(object);
  ASSERT_GT(size, kThreshold);

  this->Quarantine(object);

  ASSERT_FALSE(this->GetQuarantineBranch()->IsQuarantinedForTesting(object));

  auto stats = this->GetStats();
  ASSERT_EQ(0u, stats.size_in_bytes);
  ASSERT_EQ(0u, stats.count);
  ASSERT_EQ(0u, stats.cumulative_size_in_bytes);
  ASSERT_EQ(0u, stats.cumulative_count);
  const size_t expected_miss_count =
      this->GetQuarantineBranch()->GetCapacityInBytes() <
              this->GetConfig().max_quarantine_size
          ? 1u
          : 0u;
  ASSERT_EQ(expected_miss_count, stats.quarantine_miss_count);

  // -32 to ensure it falls into a bucket with size under the threshold.
  object = this->GetPartitionRoot()->Alloc(kThreshold - 32);
  size = this->GetObjectSize(object);
  ASSERT_LE(size, kThreshold);

  this->Quarantine(object);

  ASSERT_TRUE(this->GetQuarantineBranch()->IsQuarantinedForTesting(object));
}

TYPED_TEST(SchedulerLoopQuarantineTest, ZapMax) {
  constexpr size_t kZapMax = 8;
  constexpr size_t kObjectSize = 64;
  constexpr unsigned char kInitialByte = 0xab;
  static_assert(kInitialByte != internal::kFreedByte);

  QuarantineConfig config = this->GetConfig();
  config.zap_max = kZapMax;
  this->GetQuarantineBranch()->Configure(*this->GetQuarantineRoot(), config);

  auto& object = *static_cast<std::array<unsigned char, kObjectSize>*>(
      this->GetPartitionRoot()->Alloc(kObjectSize));
  object.fill(kInitialByte);

  this->Quarantine(&object);
  ASSERT_TRUE(this->GetQuarantineBranch()->IsQuarantinedForTesting(&object));

  for (size_t i = 0; i < kZapMax; ++i) {
    EXPECT_EQ(internal::kFreedByte, object[i]);
  }
  for (size_t i = kZapMax; i < kObjectSize; ++i) {
    EXPECT_EQ(kInitialByte, object[i]);
  }
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest, CapacityUnlimited) {
  // Capacity settings in the config are ignored for thread-bound branches.
  QuarantineConfig config = this->GetConfig();
  config.branch_capacity_in_bytes = 0;
  this->GetQuarantineBranch()->Configure(*this->GetQuarantineRoot(), config);
  EXPECT_EQ(std::numeric_limits<size_t>::max(),
            this->GetQuarantineBranch()->GetCapacityInBytes());

  constexpr size_t kObjectSize = 64;
  constexpr unsigned char kInitialByte = 0xab;
  static_assert(kInitialByte != internal::kFreedByte);
  constexpr size_t kCount = 100;
  std::vector<void*> objects;
  objects.reserve(kCount);
  for (size_t i = 0; i < kCount; ++i) {
    auto* object = static_cast<std::array<unsigned char, kObjectSize>*>(
        this->GetPartitionRoot()->Alloc(kObjectSize));
    object->fill(kInitialByte);
    auto* slot_span = internal::SlotSpanMetadata::FromSlotStart(
        SlotStart::Unchecked(object).StripTag(), this->GetPartitionRoot());
    EXPECT_TRUE(this->GetQuarantineBranch()->IsQuarantineTarget(
        this->GetPartitionRoot()->SlotSpanToBucketSizeDetails(slot_span)));
    objects.push_back(object);
    this->Quarantine(object);
  }

  for (void* object : objects) {
    EXPECT_TRUE(this->GetQuarantineBranch()->IsQuarantinedForTesting(object));
    EXPECT_EQ(internal::kFreedByte, *static_cast<const unsigned char*>(object));
  }
  auto stats = this->GetStats();
  EXPECT_EQ(kCount, stats.count);
  EXPECT_EQ(0u, stats.quarantine_miss_count);
}

TYPED_TEST(SchedulerLoopQuarantineTest, ScopedOptOut) {
  if constexpr (!TestFixture::QuarantineBranch::kThreadBound) {
    // Supported only on lock-less mode.
    GTEST_SKIP();
  }

  constexpr size_t kObjectSize = 1;
  void* object1 = this->GetPartitionRoot()->Alloc(kObjectSize);
  void* object2 = this->GetPartitionRoot()->Alloc(kObjectSize);

  {
    internal::ScopedSchedulerLoopQuarantineExclusion<
        typename TestFixture::QuarantineBranch>
        opt_out;

    this->Quarantine(object1);
    ASSERT_FALSE(this->GetQuarantineBranch()->IsQuarantinedForTesting(object1));
  }

  this->Quarantine(object2);
  ASSERT_TRUE(this->GetQuarantineBranch()->IsQuarantinedForTesting(object2));
}

// Test if partition 0 is Invalid that the exclusion still works
// on the other partitions.
TEST(SchedulerLoopQuarantineTest, ExclusionWithInvalidFirstPartition) {
#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM) && PA_BUILDFLAG(ENABLE_AUTO_PARTITIONING)
  static_assert(kNumPartitions >= 2);
  auto* root1 = allocator_shim::internal::PartitionAllocMalloc::Allocator(1);
  if (!root1) {
    GTEST_SKIP() << "Partition 1 is not initialized";
  }

  // Spawn a fresh thread where index 0 has never allocated (is invalid).
  std::thread worker([root1] {
    // Verify index 0 is invalid while index 1 is initialized/valid.
    ASSERT_FALSE(internal::ThreadCache::IsValid(internal::ThreadCache::Get(0)));

    void* ptr = root1->Alloc(16);
    auto* tcache1 = internal::ThreadCache::Get(1);
    ASSERT_TRUE(internal::ThreadCache::IsValid(tcache1));

    auto& branch = tcache1->GetSchedulerLoopQuarantineBranch();
    internal::SchedulerLoopQuarantineRoot qroot(*root1);
    branch.Configure(qroot, {.enable_quarantine = true});

    SlotStart slot_start = SlotStart::Unchecked(ptr);
    auto* slot_span =
        internal::SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root1);
    auto size_details = root1->SlotSpanToBucketSizeDetails(slot_span);

    {
      // Index 0 being invalid caused this to return early, skipping index 1's
      // opt-out. Now index 1 is correctly opted out.
      ScopedSchedulerLoopQuarantineExclusion opt_out;
      branch.Quarantine(slot_start, slot_span, size_details);
      EXPECT_FALSE(branch.IsQuarantinedForTesting(ptr));
    }
  });
  worker.join();
#else
  GTEST_SKIP()
      << "Test requires USE_ALLOCATOR_SHIM and ENABLE_AUTO_PARTITIONING";
#endif  // PA_BUILDFLAG(USE_ALLOCATOR_SHIM) &&
        // PA_BUILDFLAG(ENABLE_AUTO_PARTITIONING)
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           TaskControlledPurgeAndPause) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  auto* allocator_root = this->GetPartitionRoot();

  // Test 1: pause_in_between_tasks = true, enable_task_controlled_purge = true
  QuarantineConfig config = this->GetConfig();
  config.enable_task_controlled_purge = true;
  config.pause_in_between_tasks = true;
  branch->Configure(*root, config);

  // Starts paused.
  EXPECT_EQ(1, branch->PausedCountForTesting());

  void* object1 = allocator_root->Alloc(1);
  this->Quarantine(object1);
  EXPECT_FALSE(branch->IsQuarantinedForTesting(object1));

  // Enter task.
  branch->OnTaskStart();
  EXPECT_EQ(0, branch->PausedCountForTesting());

  void* object2 = allocator_root->Alloc(1);
  this->Quarantine(object2);
  EXPECT_TRUE(branch->IsQuarantinedForTesting(object2));

  // Exit task.
  branch->OnTaskFinish();
  EXPECT_EQ(1, branch->PausedCountForTesting());

  // Should be purged.
  EXPECT_FALSE(branch->IsQuarantinedForTesting(object2));

  // Test 2: Transition True -> False inside task
  branch->Configure(*root, config);  // Reset to true
  EXPECT_EQ(1, branch->PausedCountForTesting());

  branch->OnTaskStart();
  EXPECT_EQ(0, branch->PausedCountForTesting());

  // Reconfigure to false.
  config.pause_in_between_tasks = false;
  config.enable_task_controlled_purge = false;
  branch->Configure(*root, config);

  // Should still be active (0) inside task.
  EXPECT_EQ(0, branch->PausedCountForTesting());

  branch->OnTaskFinish();
  // Should remain active (0) after task.
  EXPECT_EQ(0, branch->PausedCountForTesting());

  // Test 3: Transition False -> True inside task
  // (Start with false)
  config.pause_in_between_tasks = false;
  config.enable_task_controlled_purge = false;
  branch->Configure(*root, config);
  EXPECT_EQ(0, branch->PausedCountForTesting());

  branch->OnTaskStart();
  EXPECT_EQ(0, branch->PausedCountForTesting());

  // Reconfigure to true.
  config.pause_in_between_tasks = true;
  config.enable_task_controlled_purge = true;
  branch->Configure(*root, config);

  // Should still be active (0) inside task.
  EXPECT_EQ(0, branch->PausedCountForTesting());

  branch->OnTaskFinish();
  // Should become paused (1) after task.
  EXPECT_EQ(1, branch->PausedCountForTesting());
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest, Usage) {
  auto* branch = this->GetQuarantineBranch();
  auto* allocator_root = this->GetPartitionRoot();

  EXPECT_EQ(0u, branch->GetUsage().count);
  EXPECT_EQ(0u, branch->GetUsage().size_in_bytes);

  void* object1 = allocator_root->Alloc(1);
  void* object2 = allocator_root->Alloc(1);
  const size_t size = this->GetObjectSize(object1);
  this->Quarantine(object1);
  this->Quarantine(object2);

  EXPECT_EQ(2u, branch->GetUsage().count);
  EXPECT_EQ(2 * size, branch->GetUsage().size_in_bytes);

  branch->Purge();

  EXPECT_EQ(0u, branch->GetUsage().count);
  EXPECT_EQ(0u, branch->GetUsage().size_in_bytes);
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest, WillPurgeOnTaskFinish) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();

  // Without task-controlled purge enabled, `OnTaskFinish()` never purges.
  QuarantineConfig config = this->GetConfig();
  config.enable_quarantine = true;
  config.enable_task_controlled_purge = false;
  config.pause_in_between_tasks = false;
  config.exclude_non_ipc_tasks = false;
  branch->Configure(*root, config);

  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
  branch->OnTaskStart();
  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
  branch->OnTaskFinish();

  // With task-controlled purge enabled, only the outermost task purges.
  config.enable_task_controlled_purge = true;
  branch->Configure(*root, config);

  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
  branch->OnTaskStart();
  EXPECT_TRUE(branch->WillPurgeOnTaskFinish());
  branch->OnTaskStart();
  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
  branch->OnTaskFinish();
  EXPECT_TRUE(branch->WillPurgeOnTaskFinish());

  branch->OnTaskFinish();
  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           BulkPurgeAvoidsThreadCacheOverflow) {
#if PA_BUILDFLAG(IS_POSIX)
  // Note: Since `HookableSchedulerLoopQuarantineBranch` doesn't depend on
  // `ThreadCache`, this test doesn't work for the branch.
  if constexpr (std::same_as<typename TestFixture::QuarantineBranchTrait,
                             internal::HookableQuarantineTraits>) {
    GTEST_SKIP();
  }
#endif  // PA_BUILDFLAG(IS_POSIX)

  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  auto* allocator_root = this->GetPartitionRoot();
  auto* tcache = allocator_root->thread_cache_for_testing();
  ASSERT_TRUE(internal::ThreadCache::IsValid(tcache));

  QuarantineConfig config = this->GetConfig();
  config.enable_quarantine = true;
  config.enable_task_controlled_purge = true;
  config.pause_in_between_tasks = true;
  branch->Configure(*root, config);

  tcache->Purge();
  branch->OnTaskStart();

  constexpr size_t kAllocSize = 32;
  constexpr size_t kCount = 128;
  std::vector<void*> ptrs;
  ptrs.reserve(kCount);
  for (size_t i = 0; i < kCount; ++i) {
    ptrs.push_back(allocator_root->Alloc(kAllocSize));
  }
  auto* slot_span = internal::SlotSpanMetadata::FromSlotStart(
      SlotStart::Unchecked(ptrs[0]).StripTag(), allocator_root);
  const size_t bucket_index =
      allocator_root->SlotSpanToBucketSizeDetails(slot_span).bucket_index();
  const uint8_t limit = tcache->bucket_for_testing(bucket_index)
                            .limit.load(std::memory_order_relaxed);
  ASSERT_GT(limit, 1u);

  tcache->Purge();
  ASSERT_EQ(0u, tcache->bucket_count_for_testing(bucket_index));

  for (void* ptr : ptrs) {
    this->Quarantine(ptr);
  }
  EXPECT_EQ(kCount, this->GetStats().count);

  // Full task-end purge should replenish the bucket up to its post-clearing
  // target (`(limit + 1) / 2`) and batch-free the remaining slots directly to
  // the root without overflowing `limit`.
  branch->OnTaskFinish();
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_EQ(static_cast<size_t>((limit + 1) / 2),
            tcache->bucket_count_for_testing(bucket_index));
}

TYPED_TEST(SchedulerLoopQuarantineTest, IsActiveAndInactiveFreeFastPath) {
  constexpr FreeFlags kQuarantineFreeFlag =
      std::same_as<typename TypeParam::BranchImpl,
                   internal::SanitizedObjectSchedulerLoopQuarantineBranch>
          ? FreeFlags::kSchedulerLoopQuarantineForSanitizedObject
          : FreeFlags::kSchedulerLoopQuarantine;

  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  PartitionRoot* allocator_root = this->GetPartitionRoot();

  EXPECT_TRUE(branch->IsActive());

  // Disable quarantine and verify freeing takes the inactive fast path without
  // quarantining or mutating quarantine stats.
  QuarantineConfig disabled_config = this->GetConfig();
  disabled_config.enable_quarantine = false;
  branch->Configure(*root, disabled_config);
  EXPECT_FALSE(branch->IsActive());

  void* keep_alive = allocator_root->Alloc(32);
  void* ptr = allocator_root->Alloc(32);
  allocator_root->Free<kQuarantineFreeFlag>(ptr);
  EXPECT_FALSE(branch->IsQuarantinedForTesting(ptr));
  auto stats = this->GetStats();
  EXPECT_EQ(0u, stats.count);
  EXPECT_EQ(0u, stats.cumulative_count);
  EXPECT_EQ(0u, stats.quarantine_miss_count);

  if constexpr (TypeParam::BranchImpl::kThreadBound) {
#if PA_BUILDFLAG(IS_POSIX)
    if constexpr (!std::same_as<typename TestFixture::QuarantineBranchTrait,
                                internal::HookableQuarantineTraits>) {
#endif  // PA_BUILDFLAG(IS_POSIX)
      // Inactive fast path should place the freed slot directly into
      // ThreadCache.
      auto* tcache = allocator_root->thread_cache_for_testing();
      ASSERT_TRUE(internal::ThreadCache::IsValid(tcache));
      auto* slot_span = internal::SlotSpanMetadata::FromSlotStart(
          SlotStart::Unchecked(ptr).StripTag(), allocator_root);
      const size_t bucket_index =
          allocator_root->SlotSpanToBucketSizeDetails(slot_span).bucket_index();
      size_t pos = 0;
      EXPECT_TRUE(tcache->IsInFreelist(SlotStart::Unchecked(ptr).StripTag(),
                                       bucket_index, pos));
#if PA_BUILDFLAG(IS_POSIX)
    }
#endif  // PA_BUILDFLAG(IS_POSIX)
  }

  // Re-enable quarantine and verify freeing resumes quarantining.
  branch->Configure(*root, this->GetConfig());
  EXPECT_TRUE(branch->IsActive());

  void* ptr2 = allocator_root->Alloc(32);
  allocator_root->Free<kQuarantineFreeFlag>(ptr2);
  EXPECT_TRUE(branch->IsQuarantinedForTesting(ptr2));
  EXPECT_EQ(1u, this->GetStats().count);

  allocator_root->Free(keep_alive);
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           IsActiveReflectsPauseAndTaskControl) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  PartitionRoot* allocator_root = this->GetPartitionRoot();

  EXPECT_TRUE(branch->IsActive());

  // `ScopedSchedulerLoopQuarantineExclusion` flips `IsActive()` off and causes
  // `Free<kSchedulerLoopQuarantine>()` to bypass quarantine via the fast path.
  {
    internal::ScopedSchedulerLoopQuarantineExclusion<
        typename TestFixture::QuarantineBranch>
        opt_out;
    EXPECT_FALSE(branch->IsActive());
    void* ptr = allocator_root->Alloc(32);
    allocator_root->Free<FreeFlags::kSchedulerLoopQuarantine>(ptr);
    EXPECT_FALSE(branch->IsQuarantinedForTesting(ptr));
    EXPECT_EQ(0u, this->GetStats().cumulative_count);
  }
  EXPECT_TRUE(branch->IsActive());

  // `pause_in_between_tasks` makes `IsActive()` false between tasks and true
  // inside tasks.
  QuarantineConfig config = this->GetConfig();
  config.pause_in_between_tasks = true;
  branch->Configure(*root, config);
  EXPECT_FALSE(branch->IsActive());

  branch->OnTaskStart();
  EXPECT_TRUE(branch->IsActive());
  branch->OnTaskFinish();
  EXPECT_FALSE(branch->IsActive());

  // `exclude_non_ipc_tasks` keeps `IsActive()` false during non-IPC tasks and
  // true during Mojo IPC tasks.
  config.pause_in_between_tasks = false;
  config.exclude_non_ipc_tasks = true;
  branch->Configure(*root, config);
  EXPECT_TRUE(branch->IsActive());

  branch->OnTaskStart(QuarantineTaskType::kNormal);
  EXPECT_FALSE(branch->IsActive());
  branch->OnTaskFinish(QuarantineTaskType::kNormal);
  EXPECT_TRUE(branch->IsActive());

  branch->OnTaskStart(QuarantineTaskType::kMojoIPC);
  EXPECT_TRUE(branch->IsActive());
  branch->OnTaskFinish(QuarantineTaskType::kMojoIPC);
  EXPECT_TRUE(branch->IsActive());
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           ShrinksExcessSlotsCapacityOnFullPurge) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  auto* allocator_root = this->GetPartitionRoot();

  constexpr size_t kWatermark =
      std::remove_pointer_t<decltype(branch)>::kMaxRetainedSlotsCapacity;
  constexpr size_t kSmallBurst = 128;
  static_assert(kSmallBurst < kWatermark);

  QuarantineConfig config = this->GetConfig();
  config.enable_quarantine = true;
  config.enable_task_controlled_purge = true;
  config.pause_in_between_tasks = true;
  branch->Configure(*root, config);

  auto run_task = [&](size_t count) {
    branch->OnTaskStart();
    for (size_t i = 0; i < count; ++i) {
      this->Quarantine(allocator_root->Alloc(16));
    }
    const size_t capacity_before_purge = branch->GetSlotsCapacityForTesting();
    branch->OnTaskFinish();
    return capacity_before_purge;
  };

  // Normal small tasks (<= watermark) should retain their `slots_` backing
  // buffer across purges without reallocating/churning.
  const size_t small_capacity = run_task(kSmallBurst);
  EXPECT_GE(small_capacity, kSmallBurst);
  EXPECT_LE(small_capacity, kWatermark);
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_EQ(small_capacity, branch->GetSlotsCapacityForTesting());

  // Repeating a normal task keeps the exact same backing capacity.
  EXPECT_EQ(small_capacity, run_task(kSmallBurst));
  EXPECT_EQ(small_capacity, branch->GetSlotsCapacityForTesting());

  // At the exact watermark boundary (`count == kWatermark`), power-of-2 growth
  // reaches `capacity == kWatermark` and retains the buffer without shrinking.
  const size_t watermark_capacity = run_task(kWatermark);
  EXPECT_EQ(kWatermark, watermark_capacity);
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_EQ(kWatermark, branch->GetSlotsCapacityForTesting());

  // Exceeding the watermark by even one entry (`kWatermark + 1`) grows `slots_`
  // past `kWatermark`, and the end-of-task full purge (`AllowScanlessPurge()`
  // -> `PurgeAllInternal()`) releases the buffer.
  const size_t spike_capacity = run_task(kWatermark + 1);
  EXPECT_GT(spike_capacity, kWatermark);
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_EQ(0u, branch->GetSlotsCapacityForTesting());

  // After shrinking from a spike, subsequent normal small tasks settle back
  // into a modest retained capacity without churning on every purge.
  const size_t post_spike_capacity = run_task(kSmallBurst);
  EXPECT_GE(post_spike_capacity, kSmallBurst);
  EXPECT_LE(post_spike_capacity, kWatermark);
  EXPECT_EQ(post_spike_capacity, branch->GetSlotsCapacityForTesting());
  EXPECT_EQ(post_spike_capacity, run_task(kSmallBurst));
  EXPECT_EQ(post_spike_capacity, branch->GetSlotsCapacityForTesting());
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           NestedTaskFinishShrinksExcessSlotsCapacity) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  auto* allocator_root = this->GetPartitionRoot();

  constexpr size_t kWatermark =
      std::remove_pointer_t<decltype(branch)>::kMaxRetainedSlotsCapacity;
  constexpr size_t kLargeBurst = kWatermark + 1;

  QuarantineConfig config = this->GetConfig();
  config.enable_quarantine = true;
  config.enable_task_controlled_purge = true;
  branch->Configure(*root, config);

  // Nested tasks should not purge or shrink until the outermost
  // `OnTaskFinish()` drops `disallow_scanless_purge_` to 0.
  branch->OnTaskStart();
  branch->OnTaskStart();
  for (size_t i = 0; i < kLargeBurst; ++i) {
    this->Quarantine(allocator_root->Alloc(16));
  }
  const size_t bloated_capacity = branch->GetSlotsCapacityForTesting();
  EXPECT_GT(bloated_capacity, kWatermark);

  branch->OnTaskFinish();
  EXPECT_EQ(kLargeBurst, this->GetStats().count);
  EXPECT_EQ(bloated_capacity, branch->GetSlotsCapacityForTesting());

  branch->OnTaskFinish();
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_EQ(0u, branch->GetSlotsCapacityForTesting());
}

TYPED_TEST(CapacityLimitedSchedulerLoopQuarantineTest,
           QuarantinePurgeDoesNotShrinkSlotsCapacity) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  auto* allocator_root = this->GetPartitionRoot();

  constexpr size_t kWatermark =
      std::remove_pointer_t<decltype(branch)>::kMaxRetainedSlotsCapacity;

  void* first_small = allocator_root->Alloc(16);
  const size_t small_slot_size = this->GetObjectSize(first_small);
  const size_t min_capacity = (kWatermark + 1) * small_slot_size;

  void* large_object = allocator_root->Alloc(min_capacity);
  const size_t large_slot_size = this->GetObjectSize(large_object);
  ASSERT_GE(large_slot_size, min_capacity);
  ASSERT_LE(large_slot_size, BucketIndexLookup::kMaxBucketSize);

  QuarantineConfig config = this->GetConfig();
  config.branch_capacity_in_bytes = large_slot_size;
  config.max_quarantine_size = BucketIndexLookup::kMaxBucketSize;
  config.enable_quarantine = true;
  branch->Configure(*root, config);

  const size_t max_small_count = large_slot_size / small_slot_size;
  ASSERT_GT(max_small_count, kWatermark);

  this->Quarantine(first_small);
  for (size_t i = 1; i < max_small_count; ++i) {
    this->Quarantine(allocator_root->Alloc(16));
  }
  const size_t bloated_capacity = branch->GetSlotsCapacityForTesting();
  EXPECT_GT(bloated_capacity, kWatermark);
  EXPECT_EQ(max_small_count, this->GetStats().count);

  // A partial purge (`target_size_in_bytes > 0`) inside `Quarantine()` must not
  // shrink `slots_`.
  this->Quarantine(allocator_root->Alloc(16));
  EXPECT_EQ(max_small_count, this->GetStats().count);
  EXPECT_EQ(bloated_capacity, branch->GetSlotsCapacityForTesting());

  // Even purging down to 0 bytes (`target_size_in_bytes == 0`) inside
  // `Quarantine()` (when `slot_size == branch_capacity_in_bytes`) must not
  // shrink `slots_` right before `RandomlyInsertIntoList()`.
  this->Quarantine(large_object);
  EXPECT_EQ(1u, this->GetStats().count);
  EXPECT_EQ(large_slot_size, this->GetStats().size_in_bytes);
  EXPECT_EQ(bloated_capacity, branch->GetSlotsCapacityForTesting());

  // Explicit `Purge()` releases the backing buffer back to 0.
  branch->Purge();
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_EQ(0u, branch->GetSlotsCapacityForTesting());
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           ActivateLazilyDisablesBranchUntilActivated) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  PartitionRoot* allocator_root = this->GetPartitionRoot();

  // Hold one object before switching to `activate_lazily = true` to verify
  // that configuring a lazy branch purges any existing quarantined entries and
  // leaves the branch disabled.
  void* pre_lazy_ptr = allocator_root->Alloc(32);
  this->Quarantine(pre_lazy_ptr);
  ASSERT_TRUE(branch->IsQuarantinedForTesting(pre_lazy_ptr));

  QuarantineConfig lazy_config = this->GetConfig();
  lazy_config.enable_quarantine = true;
  lazy_config.activate_lazily = true;
  branch->Configure(*root, lazy_config);

  EXPECT_FALSE(branch->IsQuarantineEnabledForTesting());
  EXPECT_TRUE(branch->IsPendingLazyActivationForTesting());
  EXPECT_FALSE(branch->IsActive());
  EXPECT_FALSE(branch->IsQuarantinedForTesting(pre_lazy_ptr));
  EXPECT_EQ(0u, this->GetStats().count);

  void* ptr_while_lazy = allocator_root->Alloc(32);
  this->Quarantine(ptr_while_lazy);
  EXPECT_FALSE(branch->IsQuarantinedForTesting(ptr_while_lazy));
  EXPECT_EQ(0u, this->GetStats().count);

  // Calling `Activate()` enables the branch and resumes quarantining.
  branch->Activate();

  EXPECT_TRUE(branch->IsQuarantineEnabledForTesting());
  EXPECT_FALSE(branch->IsPendingLazyActivationForTesting());
  EXPECT_TRUE(branch->IsActive());

  void* ptr_after_activate = allocator_root->Alloc(32);
  this->Quarantine(ptr_after_activate);
  EXPECT_TRUE(branch->IsQuarantinedForTesting(ptr_after_activate));
  EXPECT_EQ(1u, this->GetStats().count);

  // Idempotent on repeat calls.
  branch->Activate();
  EXPECT_TRUE(branch->IsActive());
}

TYPED_TEST(CapacityLimitedSchedulerLoopQuarantineTest,
           ActivateLazilyIgnoredOnNonThreadBoundBranch) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  PartitionRoot* allocator_root = this->GetPartitionRoot();

  QuarantineConfig lazy_config = this->GetConfig();
  lazy_config.enable_quarantine = true;
  lazy_config.activate_lazily = true;
  branch->Configure(*root, lazy_config);

  EXPECT_TRUE(branch->IsQuarantineEnabledForTesting());
  EXPECT_TRUE(branch->IsActive());

  void* ptr = allocator_root->Alloc(32);
  this->Quarantine(ptr);
  EXPECT_TRUE(branch->IsQuarantinedForTesting(ptr));
}

TYPED_TEST(ThreadBoundSchedulerLoopQuarantineTest,
           ActivateLazilyPreservesTaskControlOnActivate) {
  auto* branch = this->GetQuarantineBranch();
  auto* root = this->GetQuarantineRoot();
  PartitionRoot* allocator_root = this->GetPartitionRoot();

  QuarantineConfig lazy_config = this->GetConfig();
  lazy_config.enable_quarantine = true;
  lazy_config.enable_task_controlled_purge = true;
  lazy_config.pause_in_between_tasks = true;
  lazy_config.activate_lazily = true;
  branch->Configure(*root, lazy_config);

  EXPECT_FALSE(branch->IsQuarantineEnabledForTesting());
  EXPECT_TRUE(branch->IsPendingLazyActivationForTesting());
  EXPECT_FALSE(branch->IsActive());
  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
  EXPECT_EQ(1, branch->PausedCountForTesting());

  // Task boundaries keep the branch inactive while lazy, while tracking task
  // state so mid-task `Activate()` takes effect immediately.
  branch->OnTaskStart();
  EXPECT_FALSE(branch->IsActive());
  EXPECT_FALSE(branch->WillPurgeOnTaskFinish());
  EXPECT_EQ(0, branch->PausedCountForTesting());
  void* ptr_before_activate = allocator_root->Alloc(32);
  this->Quarantine(ptr_before_activate);
  EXPECT_FALSE(branch->IsQuarantinedForTesting(ptr_before_activate));

  // Activating mid-task activates quarantine immediately for the running task
  // and applies task-controlled purge/pause on `OnTaskFinish()`.
  branch->Activate();

  EXPECT_TRUE(branch->IsQuarantineEnabledForTesting());
  EXPECT_FALSE(branch->IsPendingLazyActivationForTesting());
  EXPECT_TRUE(branch->IsActive());
  EXPECT_TRUE(branch->WillPurgeOnTaskFinish());
  EXPECT_EQ(0, branch->PausedCountForTesting());

  void* ptr_after_activate = allocator_root->Alloc(32);
  this->Quarantine(ptr_after_activate);
  EXPECT_TRUE(branch->IsQuarantinedForTesting(ptr_after_activate));
  EXPECT_EQ(1u, this->GetStats().count);

  branch->OnTaskFinish();
  EXPECT_FALSE(branch->IsQuarantinedForTesting(ptr_after_activate));
  EXPECT_EQ(0u, this->GetStats().count);
  EXPECT_FALSE(branch->IsActive());
  EXPECT_EQ(1, branch->PausedCountForTesting());
}

}  // namespace

#endif  // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

}  // namespace partition_alloc
