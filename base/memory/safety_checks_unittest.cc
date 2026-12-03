// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/safety_checks.h"

#include "base/allocator/partition_alloc_features.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "partition_alloc/partition_address_space.h"
#include "partition_alloc/partition_root.h"
#include "partition_alloc/partition_stats.h"
#include "partition_alloc/scheduler_loop_quarantine.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#include "partition_alloc/tagging.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !PA_BUILDFLAG(HAS_64_BIT_POINTERS)
#include "partition_alloc/address_pool_manager_bitmap.h"
#endif

namespace {
using base::internal::is_memory_safety_checked;
using base::internal::MemorySafetyCheck;

// Normal object: should be targeted by no additional |MemorySafetyCheck|.
struct DefaultChecks {
 public:
  char data[16];
};

// Annotated object: should have |base::internal::kSanitizedObject|.
struct AdvancedChecks {
  SANITIZED_OBJECT();

 public:
  char data[16];
};

// Annotated object: should have |base::internal::kSanitizedObject|.
struct AnotherAdvancedChecks {
  SANITIZED_OBJECT();

 public:
  char data[16];
};

// Annotated and aligned object for testing aligned allocations.
constexpr int kLargeAlignment = 2 * __STDCPP_DEFAULT_NEW_ALIGNMENT__;
struct alignas(kLargeAlignment) AlignedAdvancedChecks {
  SANITIZED_OBJECT();

 public:
  char data[16];
};

struct PrivateInheritanceWithInheritMacro : private AdvancedChecks {
  INHERIT_SANITIZED_OBJECT(AdvancedChecks);
};
static_assert(
    is_memory_safety_checked<PrivateInheritanceWithInheritMacro,
                             MemorySafetyCheck::kForcePartitionAlloc>);

struct PrivateInheritanceWithDefaultMacro : private AdvancedChecks {
  NO_SANITIZED_OBJECT();
};
static_assert(
    !is_memory_safety_checked<PrivateInheritanceWithDefaultMacro,
                              MemorySafetyCheck::kForcePartitionAlloc>);

struct MultipleInheritanceWithInheritMacro : AdvancedChecks,
                                             AnotherAdvancedChecks {
  INHERIT_SANITIZED_OBJECT(AdvancedChecks);
};
static_assert(
    is_memory_safety_checked<MultipleInheritanceWithInheritMacro,
                             MemorySafetyCheck::kForcePartitionAlloc>);

struct MultipleInheritanceWithDefaultMacro : AdvancedChecks,
                                             AnotherAdvancedChecks {
  NO_SANITIZED_OBJECT();
};
static_assert(
    !is_memory_safety_checked<MultipleInheritanceWithDefaultMacro,
                              MemorySafetyCheck::kForcePartitionAlloc>);

struct AdvancedChecksWithPartialOverwrite {
  SANITIZED_OBJECT(kNone, kForcePartitionAlloc);

 public:
  char data[16];
};
static_assert(
    !is_memory_safety_checked<AdvancedChecksWithPartialOverwrite,
                              MemorySafetyCheck::kForcePartitionAlloc>);

struct InheritanceWithPartialOverwrite : private AdvancedChecks {
  INHERIT_SANITIZED_OBJECT(AdvancedChecks, kNone, kForcePartitionAlloc);
};
static_assert(
    !is_memory_safety_checked<InheritanceWithPartialOverwrite,
                              MemorySafetyCheck::kForcePartitionAlloc>);

// The macro may hook memory allocation/deallocation but should forward the
// request to PA or any other allocator via
// |HandleMemorySafetyCheckedOperator***|.
TEST(MemorySafetyCheckTest, AllocatorFunctions) {
  static_assert(
      !is_memory_safety_checked<DefaultChecks,
                                MemorySafetyCheck::kForcePartitionAlloc>);
  static_assert(
      is_memory_safety_checked<AdvancedChecks,
                               MemorySafetyCheck::kForcePartitionAlloc>);
  static_assert(
      is_memory_safety_checked<AlignedAdvancedChecks,
                               MemorySafetyCheck::kForcePartitionAlloc>);

  // void* operator new(std::size_t count);
  auto* ptr1 = new DefaultChecks();
  auto* ptr2 = new AdvancedChecks();
  EXPECT_NE(ptr1, nullptr);
  EXPECT_NE(ptr2, nullptr);

// AdvancedChecks is kForcePartitionAlloc.
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  EXPECT_TRUE(partition_alloc::IsManagedByPartitionAlloc(
      reinterpret_cast<uintptr_t>(partition_alloc::UntagPtr(ptr2))));
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

  // void operator delete(void* ptr);
  delete ptr1;
  delete ptr2;

  // void* operator new(std::size_t count, std::align_val_t alignment)
  ptr1 = new (std::align_val_t(64)) DefaultChecks();
  ptr2 = new (std::align_val_t(64)) AdvancedChecks();
  EXPECT_NE(ptr1, nullptr);
  EXPECT_NE(ptr2, nullptr);

// AdvancedChecks is kForcePartitionAlloc.
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  EXPECT_TRUE(partition_alloc::IsManagedByPartitionAlloc(
      reinterpret_cast<uintptr_t>(partition_alloc::UntagPtr(ptr2))));
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

  // void operator delete(void* ptr, std::align_val_t alignment)
  ::operator delete(ptr1, std::align_val_t(64));
  AdvancedChecks::operator delete(ptr2, std::align_val_t(64));

  // void* operator new(std::size_t count, std::align_val_t alignment)
  auto* ptr3 = new AlignedAdvancedChecks();
  EXPECT_NE(ptr3, nullptr);

// AlignedAdvancedChecks is kForcePartitionAlloc.
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  EXPECT_TRUE(partition_alloc::IsManagedByPartitionAlloc(
      reinterpret_cast<uintptr_t>(partition_alloc::UntagPtr(ptr3))));
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

  // void operator delete(void* ptr, std::align_val_t alignment)
  delete ptr3;

  // void* operator new(std::size_t, void* ptr)
  alignas(AlignedAdvancedChecks) char data[32];
  ptr1 = new (data) DefaultChecks();
  ptr2 = new (data) AdvancedChecks();
  ptr3 = new (data) AlignedAdvancedChecks();
}

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

TEST(MemorySafetyCheckTest, SchedulerLoopQuarantine) {
  auto* root = allocator_shim::internal::PartitionAllocMalloc::Allocator();
  auto& branch = root->scheduler_loop_quarantine_for_sanitized_object_;

  // Skip if AMSC quarantine is not configured. `base::ScopedFeatureList` does
  // not work here because the default `PartitionRoot` is configured before
  // running this test.
  if (!branch.IsQuarantineEnabledForTesting()) {
    GTEST_SKIP();
  }

  static_assert(
      !is_memory_safety_checked<DefaultChecks,
                                MemorySafetyCheck::kSchedulerLoopQuarantine>);
  static_assert(
      is_memory_safety_checked<AdvancedChecks,
                               MemorySafetyCheck::kSchedulerLoopQuarantine>);

  // This test intentionally inspects pointers after `delete` to verify
  // PartitionAlloc quarantine and zapping behavior.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wlifetime-safety-use-after-free"
#endif
  auto* ptr1 = new DefaultChecks();
  ASSERT_NE(ptr1, nullptr);
  delete ptr1;
  EXPECT_FALSE(branch.IsQuarantinedForTesting(ptr1));

  auto* ptr2 = new AdvancedChecks();
  ASSERT_NE(ptr2, nullptr);
  UNSAFE_TODO(memset(ptr2->data, 'A', sizeof(ptr2->data)));
  delete ptr2;
  EXPECT_TRUE(branch.IsQuarantinedForTesting(ptr2));

  // Dereferencing `ptr` is still undefined behavior, but we can say it is
  // somewhat defined as this test is gated behind
  // `PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)`.
  // I believe behavior here is concrete enough to be tested, but it can be
  // affected by changes in PA. Please disable this test if it flakes.
  EXPECT_NE(ptr2->data[0], 'A');
  EXPECT_NE(ptr2->data[15], 'A');
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

  branch.Purge();
}

class LeakedSanitizedObjectTest : public testing::Test {
 public:
  LeakedSanitizedObjectTest() = default;

  void TearDown() override {
    partition_alloc::PartitionRoot::ClearIntendedLeakStatsForTesting();
  }
};

class TestClass1 {
  LEAKED_SANITIZED_OBJECT();

 public:
  TestClass1() = default;

 private:
  uintptr_t value1_ = 0u;
  uintptr_t value2_ = 1u;

  FRIEND_TEST_ALL_PREFIXES(LeakedSanitizedObjectTest, InfiniteQuarantine);
  FRIEND_TEST_ALL_PREFIXES(LeakedSanitizedObjectTest, DumpLeakStats);
};

class TestClass2 {
  LEAKED_SANITIZED_OBJECT();

 public:
  TestClass2() = default;

 private:
  uintptr_t value1_ = 0u;
  uintptr_t value2_ = 1u;

  FRIEND_TEST_ALL_PREFIXES(LeakedSanitizedObjectTest, InfiniteQuarantine);
};

TEST_F(LeakedSanitizedObjectTest, InfiniteQuarantine) {
  // This test intentionally inspects `obj1` after `delete` to verify
  // PartitionAlloc quarantine and zapping behavior.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wlifetime-safety-use-after-free"
#endif
  TestClass1* obj1 = new TestClass1;
  ASSERT_NE(obj1, nullptr);
  // Firstly confirm that the `obj1` was allocated by PartitionAllocator
  // RegularPool. Not BRPPool.
  EXPECT_TRUE(partition_alloc::IsManagedByPartitionAllocRegularPool(
      reinterpret_cast<uintptr_t>(partition_alloc::UntagPtr(obj1))));
  delete obj1;

  auto* root = partition_alloc::PartitionRoot::GetRootFromAddress(obj1);
  ASSERT_NE(root, nullptr);
  EXPECT_EQ(root, base::internal::LeakedSecurityObjectAllocator());
  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch(root);
  EXPECT_FALSE(branch.IsQuarantined(obj1));
  // Compare between TestClass1::kZapValue and the obj1's zap value.
  EXPECT_EQ((*(uint64_t*)obj1 >> 8) & 0xFFFFFFFFu,
            TestClass1::kPartitionAllocSanitizedObjectTypeId);
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
  // TestClass1 and TestClass2 must have different zap values.
  EXPECT_NE(TestClass1::kPartitionAllocSanitizedObjectTypeId,
            TestClass2::kPartitionAllocSanitizedObjectTypeId);
}

class TestPartitionStatsDumper final
    : public partition_alloc::PartitionStatsDumper {
 public:
  void PartitionDumpTotals(
      const char* partition_name,
      const partition_alloc::PartitionMemoryStats*) override {}
  void PartitionsDumpBucketStats(
      const char* partition_name,
      const partition_alloc::PartitionBucketMemoryStats*) override {}
  void DumpIntendedLeak(uint32_t type_id, size_t size) override {
    intended_leaks_.insert(std::make_pair(type_id, size));
  }

  const base::flat_map<uint32_t, size_t>& intended_leaks() const {
    return intended_leaks_;
  }

 private:
  base::flat_map<uint32_t, size_t> intended_leaks_;
};

// Need to check whether MallocDumpProvider reports leaked objects or not.
TEST_F(LeakedSanitizedObjectTest, DumpLeakStats) {
  TestClass1* obj1 = new TestClass1;
  ASSERT_NE(obj1, nullptr);
  // Firstly confirm that the `obj1` was allocated by PartitionAllocator
  // RegularPool. Not BRPPool.
  EXPECT_TRUE(partition_alloc::IsManagedByPartitionAllocRegularPool(
      reinterpret_cast<uintptr_t>(partition_alloc::UntagPtr(obj1))));
  delete obj1;

  TestPartitionStatsDumper dumper;
  // PartitionRoot::DumpStats() should invoke this stats? Or
  // ReportPartitionMemoryDump() should invoke this function?
  // (but original/malloc allocator is different from the root)
  partition_alloc::PartitionRoot::DumpIntendedLeakStats(&dumper);

  const auto& reported_leaks = dumper.intended_leaks();
  EXPECT_EQ(1u, reported_leaks.size());

  const auto& iterator_test_class1 =
      reported_leaks.find(TestClass1::kPartitionAllocSanitizedObjectTypeId);
  ASSERT_NE(reported_leaks.cend(), iterator_test_class1);

  const auto* root = base::internal::LeakedSecurityObjectAllocator();
  // Reported size is bucket's slot_size. Not equal to requested size.
  // Need to obtain bucket's slot_size and compare.
  // If FreeWithSize(), i.e. Free<kSizeHint>() is available, we know requested
  // size at free().
  size_t slot_size =
      root->GetSlotSizeFromRequestedSizeForTesting(sizeof(TestClass1));
  EXPECT_EQ(slot_size, iterator_test_class1->second);
}

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

}  // namespace
