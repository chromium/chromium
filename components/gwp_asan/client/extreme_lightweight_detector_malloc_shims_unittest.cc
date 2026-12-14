// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/gwp_asan/client/extreme_lightweight_detector_malloc_shims.h"

#include <cstdint>

#include "base/test/multiprocess_test.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/internal/partition_root_internal.h"  // nogncheck
#include "partition_alloc/shim/allocator_shim.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <memory>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/debug/alias.h"
#include "base/location.h"
#include "base/process/process.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "partition_alloc/partition_lock.h"
#endif

namespace gwp_asan::internal {

namespace {

constexpr size_t kSamplingFrequency = 10;
constexpr size_t kQuarantineCapacityForSmallObjectsInBytes = 4096;
constexpr size_t kQuarantineCapacityForLargeObjectsInBytes = 4096;
constexpr size_t kObjectSizeThresholdInBytes = 256;

// Number of loop iterations required to definitely hit a sampled allocation.
constexpr size_t kLoopIterations = kSamplingFrequency * 10;

constexpr int kSuccess = 0;
constexpr int kFailure = 1;

class ExtremeLightweightDetectorMallocShimsTest
    : public base::MultiProcessTest {
 public:
  static void MultiprocessTestSetup() {
    allocator_shim::ConfigurePartitionsForTesting();
    InstallHooksForTesting();
  }

  static void InstallHooksForTesting() {
    InstallExtremeLightweightDetectorHooks(
        {.sampling_frequency = kSamplingFrequency,
         .quarantine_capacity_for_small_objects_in_bytes =
             kQuarantineCapacityForSmallObjectsInBytes,
         .quarantine_capacity_for_large_objects_in_bytes =
             kQuarantineCapacityForLargeObjectsInBytes,
         .object_size_threshold_in_bytes = kObjectSizeThresholdInBytes});
  }

 protected:
  void RunTest(const char* name) {
    base::Process process = SpawnChild(name);
    int exit_code = -1;
    ASSERT_TRUE(WaitForMultiprocessTestChildExit(
        process, TestTimeouts::action_max_timeout(), &exit_code));
    EXPECT_EQ(exit_code, kSuccess);
  }
};

MULTIPROCESS_TEST_MAIN_WITH_SETUP(
    Basic,
    ExtremeLightweightDetectorMallocShimsTest::MultiprocessTestSetup) {
  auto& small_quarantine = GetEludQuarantineBranchForSmallObjectsForTesting();
  auto& large_quarantine = GetEludQuarantineBranchForLargeObjectsForTesting();

  struct SmallObject {
    using TypeTag = SmallObject*;
    static constexpr bool IsAligned() { return false; }
    char c[42];
  };
  CHECK_LT(sizeof(SmallObject), kObjectSizeThresholdInBytes);

  struct alignas(64) AlignedSmallObject {
    using TypeTag = AlignedSmallObject*;
    static constexpr bool IsAligned() { return true; }
    char c[1];
  };
  CHECK_LT(sizeof(AlignedSmallObject), kObjectSizeThresholdInBytes);

  struct LargeObject {
    using TypeTag = LargeObject*;
    static constexpr bool IsAligned() { return false; }
    char c[1234];
  };
  CHECK_GT(sizeof(LargeObject), kObjectSizeThresholdInBytes);

  auto try_to_quarantine =
      []<typename ObjectType>(
          ExtremeLightweightDetectorQuarantineBranch& quarantine_branch,
          ObjectType* unused_type_tag) -> ObjectType* {
    for (size_t i = 0; i < kLoopIterations; ++i) {
      // macOS defers the actual deallocation when `free` is called (i.e. `free`
      // returns immediately without actually deallocating the memory pointed to
      // by the given pointer). It's not easy to predict when `Quarantine` is
      // called. However, `operator delete` doesn't defer the deallocation. It
      // calls `malloc_zone_free` in sync (As of Jan 2024). So, new/delete is
      // used instead of malloc/free here.
      // This test intentionally inspects `ptr` after `delete` to verify ELUD
      // quarantine and zapped metadata.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wlifetime-safety-use-after-free"
#endif
      ObjectType* ptr = new ObjectType();
      delete ptr;
      if (quarantine_branch.IsQuarantinedForTesting(ptr)) {
        return ptr;
      }
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
    }
    return nullptr;
  };

  auto test_usable_size_and_object_size = []<typename ObjectType>(
                                              ObjectType* object) {
    uint64_t word = *reinterpret_cast<uint64_t*>(object);
    size_t usable_size = (~word & 0x0000FFFE00000000u) >> 32;
    size_t object_size = (~word & 0x00000000FFFF0000u) >> 16;
    bool is_aligned = ~word & 0x0000000100000000u;
    partition_alloc::UntaggedSlotStart slot_start =
        partition_alloc::SlotStart::Unchecked(object).StripTag();
    partition_alloc::internal::SlotSpanMetadata* slot_span =
        partition_alloc::internal::SlotSpanMetadata::FromSlotStart(slot_start);
    partition_alloc::PartitionRoot* root =
        partition_alloc::PartitionRoot::FromSlotSpanMetadata(slot_span);
    EXPECT_EQ(usable_size, root->GetSlotUsableSize(slot_span));
    if (object_size) {
      EXPECT_EQ(object_size, sizeof *object);
    }
    // Operator delete with alignment is currently guarded with
    // SHIM_SUPPORTS_SIZED_DEALLOC.
#if PA_BUILDFLAG(SHIM_SUPPORTS_SIZED_DEALLOC)
    EXPECT_EQ(is_aligned, ObjectType::IsAligned());
#else
    EXPECT_FALSE(is_aligned);
#endif  // PA_BUILDFLAG(SHIM_SUPPORTS_SIZED_DEALLOC)
  };

  SmallObject* small_object =
      try_to_quarantine(small_quarantine, SmallObject::TypeTag());
  EXPECT_TRUE(small_object);
  EXPECT_TRUE(small_quarantine.IsQuarantinedForTesting(small_object));
  EXPECT_FALSE(large_quarantine.IsQuarantinedForTesting(small_object));
  test_usable_size_and_object_size(small_object);
  small_quarantine.Purge();

  AlignedSmallObject* aligned_small_object =
      try_to_quarantine(small_quarantine, AlignedSmallObject::TypeTag());
  EXPECT_TRUE(aligned_small_object);
  EXPECT_TRUE(small_quarantine.IsQuarantinedForTesting(aligned_small_object));
  EXPECT_FALSE(large_quarantine.IsQuarantinedForTesting(aligned_small_object));
  test_usable_size_and_object_size(aligned_small_object);
  small_quarantine.Purge();

  LargeObject* large_object =
      try_to_quarantine(large_quarantine, LargeObject::TypeTag());
  EXPECT_TRUE(large_object);
  EXPECT_FALSE(small_quarantine.IsQuarantinedForTesting(large_object));
  EXPECT_TRUE(large_quarantine.IsQuarantinedForTesting(large_object));
  test_usable_size_and_object_size(large_object);
  large_quarantine.Purge();

  return ::testing::Test::HasFailure() ? kFailure : kSuccess;
}

TEST_F(ExtremeLightweightDetectorMallocShimsTest, Basic) {
  RunTest("Basic");
}

#if defined(ARCH_CPU_64_BITS)
MULTIPROCESS_TEST_MAIN_WITH_SETUP(
    TaggedNonPartitionAllocPointer,
    ExtremeLightweightDetectorMallocShimsTest::MultiprocessTestSetup) {
  // Simulate a pointer allocated by an MTE-enabled system allocator (carrying a
  // non-zero tag in bits [59:56]) when PartitionAlloc itself does not own the
  // address. `Quarantine()` must return false without tripping `PA_DCHECK` in
  // `UntaggedAddr::FromUntaggedValue()`.
  alignas(16) char stack_object[32] = {};
  void* tagged_non_pa_ptr = reinterpret_cast<void*>(
      reinterpret_cast<uintptr_t>(stack_object) | (uint64_t{0x5} << 56));
  EXPECT_FALSE(QuarantineObjectForTesting(tagged_non_pa_ptr));
  return ::testing::Test::HasFailure() ? kFailure : kSuccess;
}

TEST_F(ExtremeLightweightDetectorMallocShimsTest,
       TaggedNonPartitionAllocPointer) {
  RunTest("TaggedNonPartitionAllocPointer");
}
#endif  // defined(ARCH_CPU_64_BITS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
// Returns the exit code of the forked child `pid`, or `kFailure` if the child
// times out (e.g., waiting on a lock that will never be released).
int WaitForForkedChild(pid_t pid) {
  CHECK_GT(pid, 0);
  base::Process child(pid);
  int exit_code = -1;
  if (!child.WaitForExitWithTimeout(TestTimeouts::action_timeout(),
                                    &exit_code)) {
    child.Terminate(kFailure, /*wait=*/true);
    return kFailure;
  }
  return exit_code;
}

bool CanQuarantineObject(
    ExtremeLightweightDetectorQuarantineBranch& quarantine_branch,
    size_t size) {
  for (size_t i = 0; i < kLoopIterations; ++i) {
    void* ptr = std::malloc(size);
    base::debug::Alias(&ptr);
    std::free(ptr);
    // This test intentionally inspects `ptr` after `free` to verify ELUD
    // quarantine behavior.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wlifetime-safety-use-after-free"
#endif
    if (quarantine_branch.IsQuarantinedForTesting(ptr)) {
      return true;
    }
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
  }
  return false;
}

std::atomic<bool> g_entered_fork_prepare = false;

// `fork()` while another thread holds quarantine branch locks must wait for
// them in the parent and reinitialize them in the child so both processes keep
// quarantining without deadlocking.
MULTIPROCESS_TEST_MAIN_WITH_SETUP(
    ForkWhileQuarantineIsLocked,
    ExtremeLightweightDetectorMallocShimsTest::MultiprocessTestSetup) {
  auto& small_quarantine = GetEludQuarantineBranchForSmallObjectsForTesting();
  auto& large_quarantine = GetEludQuarantineBranchForLargeObjectsForTesting();

  // Registered after ELUD's handler, so LIFO prepare order runs this inside
  // `fork()` immediately before `BeforeForkInParent()`. Waiting on this flag
  // in `lock_holder` ensures `BeforeForkInParent()` actually contends on the
  // held locks even if the main thread is preempted before calling `fork()`.
  CHECK_EQ(pthread_atfork(
               +[] {
                 g_entered_fork_prepare.store(true, std::memory_order_release);
               },
               nullptr, nullptr),
           0);

  // Hold both branch locks on another thread, as a thread inside `Quarantine()`
  // would. Avoid allocations while holding the locks.
  std::atomic<bool> locked = false;
  base::Thread lock_holder("LockHolder");
  CHECK(lock_holder.Start());
  lock_holder.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        partition_alloc::internal::ScopedGuard small_guard(
            small_quarantine.GetLockForTesting());
        partition_alloc::internal::ScopedGuard large_guard(
            large_quarantine.GetLockForTesting());
        locked.store(true, std::memory_order_release);
        while (!g_entered_fork_prepare.load(std::memory_order_acquire)) {
          base::PlatformThread::YieldCurrentThread();
        }
        // Give `BeforeForkInParent()` time to block on the held locks before
        // releasing them.
        base::PlatformThread::Sleep(base::Milliseconds(10));
      }));
  while (!locked.load(std::memory_order_acquire)) {
    base::PlatformThread::YieldCurrentThread();
  }

  pid_t pid = fork();
  PCHECK(pid >= 0);
  if (pid == 0) {
    bool ok = CanQuarantineObject(small_quarantine, 42) &&
              CanQuarantineObject(large_quarantine, 1234);
    _exit(ok ? kSuccess : kFailure);
  }
  lock_holder.Stop();
  if (WaitForForkedChild(pid) != kSuccess) {
    return kFailure;
  }
  bool ok = CanQuarantineObject(small_quarantine, 42) &&
            CanQuarantineObject(large_quarantine, 1234);
  return ok ? kSuccess : kFailure;
}

TEST_F(ExtremeLightweightDetectorMallocShimsTest, ForkWhileQuarantineIsLocked) {
  RunTest("ForkWhileQuarantineIsLocked");
}

// Forking before `TryInitSlow()` initializes the quarantine must leave both
// parent and child able to initialize and quarantine afterward.
MULTIPROCESS_TEST_MAIN_WITH_SETUP(
    ForkBeforeQuarantineInitialized,
    ExtremeLightweightDetectorMallocShimsTest::InstallHooksForTesting) {
  pid_t pid = fork();
  PCHECK(pid >= 0);
  if (pid == 0) {
    allocator_shim::ConfigurePartitionsForTesting();
    auto& small_quarantine = GetEludQuarantineBranchForSmallObjectsForTesting();
    _exit(CanQuarantineObject(small_quarantine, 42) ? kSuccess : kFailure);
  }
  if (WaitForForkedChild(pid) != kSuccess) {
    return kFailure;
  }
  allocator_shim::ConfigurePartitionsForTesting();
  auto& small_quarantine = GetEludQuarantineBranchForSmallObjectsForTesting();
  return CanQuarantineObject(small_quarantine, 42) ? kSuccess : kFailure;
}

TEST_F(ExtremeLightweightDetectorMallocShimsTest,
       ForkBeforeQuarantineInitialized) {
  RunTest("ForkBeforeQuarantineInitialized");
}

void FreeInAtforkHandler() {
  for (size_t i = 0; i < kLoopIterations; ++i) {
    void* ptr = std::malloc(42);
    base::debug::Alias(&ptr);
    std::free(ptr);
  }
}

void SetupWithEarlierAtforkHandler() {
  allocator_shim::ConfigurePartitionsForTesting();
  CHECK_EQ(pthread_atfork(FreeInAtforkHandler, FreeInAtforkHandler,
                          FreeInAtforkHandler),
           0);
  ExtremeLightweightDetectorMallocShimsTest::InstallHooksForTesting();
}

// A `pthread_atfork()` handler registered before ELUD runs while ELUD holds
// its locks (in prepare, parent, and child). Calling `free()` from such a
// handler must not re-acquire ELUD's locks.
MULTIPROCESS_TEST_MAIN_WITH_SETUP(ForkWithEarlierAtforkHandlerFreeingMemory,
                                  SetupWithEarlierAtforkHandler) {
  auto& small_quarantine = GetEludQuarantineBranchForSmallObjectsForTesting();

  pid_t pid = fork();
  PCHECK(pid >= 0);
  if (pid == 0) {
    _exit(CanQuarantineObject(small_quarantine, 42) ? kSuccess : kFailure);
  }
  if (WaitForForkedChild(pid) != kSuccess) {
    return kFailure;
  }
  return CanQuarantineObject(small_quarantine, 42) ? kSuccess : kFailure;
}

TEST_F(ExtremeLightweightDetectorMallocShimsTest,
       ForkWithEarlierAtforkHandlerFreeingMemory) {
  RunTest("ForkWithEarlierAtforkHandlerFreeingMemory");
}

// Stress-tests `fork()` while multiple threads concurrently trigger ELUD lazy
// initialization (`TryInitSlow()` / `init_lock`), quarantine, and dequarantine
// paths.
MULTIPROCESS_TEST_MAIN_WITH_SETUP(
    ForkUnderConcurrentFrees,
    ExtremeLightweightDetectorMallocShimsTest::MultiprocessTestSetup) {
  constexpr size_t kNumWorkers = 4;
  std::atomic<size_t> started_workers = 0;
  std::atomic<bool> stop = false;
  std::vector<std::unique_ptr<base::Thread>> workers;
  workers.reserve(kNumWorkers);
  for (size_t i = 0; i < kNumWorkers; ++i) {
    workers.push_back(std::make_unique<base::Thread>("EludForkWorker"));
    CHECK(workers.back()->Start());
    workers.back()->task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&] {
          started_workers.fetch_add(1, std::memory_order_release);
          while (!stop.load(std::memory_order_relaxed)) {
            void* small_ptr = std::malloc(42);
            base::debug::Alias(&small_ptr);
            std::free(small_ptr);
            void* large_ptr = std::malloc(1234);
            base::debug::Alias(&large_ptr);
            std::free(large_ptr);
          }
        }));
  }
  while (started_workers.load(std::memory_order_acquire) < kNumWorkers) {
    base::PlatformThread::YieldCurrentThread();
  }

  int result = kSuccess;
  for (int i = 0; i < 5; ++i) {
    pid_t pid = fork();
    PCHECK(pid >= 0);
    if (pid == 0) {
      auto& small_quarantine =
          GetEludQuarantineBranchForSmallObjectsForTesting();
      auto& large_quarantine =
          GetEludQuarantineBranchForLargeObjectsForTesting();
      bool ok = CanQuarantineObject(small_quarantine, 42) &&
                CanQuarantineObject(large_quarantine, 1234);
      _exit(ok ? kSuccess : kFailure);
    }
    if (WaitForForkedChild(pid) != kSuccess) {
      result = kFailure;
      break;
    }
  }

  stop.store(true, std::memory_order_relaxed);
  for (auto& worker : workers) {
    worker->Stop();
  }
  if (result != kSuccess) {
    return kFailure;
  }
  auto& small_quarantine = GetEludQuarantineBranchForSmallObjectsForTesting();
  auto& large_quarantine = GetEludQuarantineBranchForLargeObjectsForTesting();
  bool ok = CanQuarantineObject(small_quarantine, 42) &&
            CanQuarantineObject(large_quarantine, 1234);
  return ok ? kSuccess : kFailure;
}

TEST_F(ExtremeLightweightDetectorMallocShimsTest, ForkUnderConcurrentFrees) {
  RunTest("ForkUnderConcurrentFrees");
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

}  // namespace

}  // namespace gwp_asan::internal
