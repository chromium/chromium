// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/persistent_memory_allocator.h"

#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/memory_mapped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/shared_memory_mapping.h"
#include "base/memory/writable_shared_memory_region.h"
#include "base/metrics/histogram.h"
#include "base/rand_util.h"
#include "base/strings/safe_sprintf.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/simple_thread.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"

#if BUILDFLAG(IS_WIN)
#include "base/features.h"
#endif

namespace base {

namespace {

const uint32_t TEST_MEMORY_SIZE = 1 << 20;   // 1 MiB
const uint32_t TEST_MEMORY_PAGE = 64 << 10;  // 64 KiB
const uint32_t TEST_ID = 12345;
const char TEST_NAME[] = "TestAllocator";

void SetFileLength(const base::FilePath& path, size_t length) {
  {
    File file(path, File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE);
    DCHECK(file.IsValid());
    ASSERT_TRUE(file.SetLength(static_cast<int64_t>(length)));
  }

  std::optional<int64_t> actual_length = GetFileSize(path);
  DCHECK(actual_length.has_value());
  DCHECK_EQ(length, static_cast<size_t>(actual_length.value()));
}

}  // namespace

typedef PersistentMemoryAllocator::Reference Reference;

class PersistentMemoryAllocatorTest : public testing::Test {
 public:
  // This can't be statically initialized because it's value isn't defined
  // in the PersistentMemoryAllocator header file. Instead, it's simply set
  // in the constructor.
  uint32_t kAllocAlignment;

  struct TestObject1 {
    static constexpr uint32_t kPersistentTypeId = 1;
    static constexpr size_t kExpectedInstanceSize = 4 + 1 + 3;
    int32_t onething;
    char oranother;
  };

  struct TestObject2 {
    static constexpr uint32_t kPersistentTypeId = 2;
    static constexpr size_t kExpectedInstanceSize = 8 + 4 + 4 + 8 + 8;
    int64_t thiis;
    int32_t that;
    float andthe;
    double other;
    char thing[8];
  };

  PersistentMemoryAllocatorTest() {
    kAllocAlignment = GetAllocAlignment();
    mem_segment_ = base::HeapArray<char>::Uninit(TEST_MEMORY_SIZE);
  }

  void SetUp() override {
    allocator_.reset();
    UNSAFE_TODO(::memset(mem_segment_.data(), 0, TEST_MEMORY_SIZE));
    allocator_ = std::make_unique<PersistentMemoryAllocator>(
        mem_segment_.data(), TEST_MEMORY_SIZE, TEST_MEMORY_PAGE, TEST_ID,
        TEST_NAME, PersistentMemoryAllocator::kReadWrite);
  }

  void TearDown() override { allocator_.reset(); }

  unsigned CountIterables() {
    PersistentMemoryAllocator::Iterator iter(allocator_.get());
    uint32_t type;
    unsigned count = 0;
    while (iter.GetNext(&type) != 0) {
      ++count;
    }
    return count;
  }

  static uint32_t GetAllocAlignment() {
    return PersistentMemoryAllocator::kAllocAlignment;
  }

  HistogramBase* GetUsedHistogram() { return allocator_->used_histogram_; }

  static constexpr size_t kFreePtrOffset = 40;
  static constexpr size_t kTailPtrOffset = 44;
  static constexpr size_t kNextOffset = 3 * sizeof(uint32_t);

  uint32_t ReadUint32At(size_t offset) const {
    uint32_t value = 0;
    byte_span_from_ref(value).copy_from(
        as_bytes(mem_segment_.subspan(offset, sizeof(uint32_t))));
    return value;
  }

  void WriteUint32At(size_t offset, uint32_t value) {
    as_writable_bytes(mem_segment_.subspan(offset, sizeof(uint32_t)))
        .copy_from(byte_span_from_ref(value));
  }

 protected:
  base::HeapArray<char> mem_segment_;
  std::unique_ptr<PersistentMemoryAllocator> allocator_;
};

TEST_F(PersistentMemoryAllocatorTest, AllocateAndIterate) {
  allocator_->CreateTrackingHistograms(allocator_->Name());

  std::string base_name(TEST_NAME);
  EXPECT_EQ(TEST_ID, allocator_->Id());
  EXPECT_TRUE(allocator_->used_histogram_);
  EXPECT_EQ("UMA.PersistentAllocator." + base_name + ".UsedPct",
            allocator_->used_histogram_->histogram_name());
  EXPECT_EQ(PersistentMemoryAllocator::MEMORY_INITIALIZED,
            allocator_->GetMemoryState());

  // Get base memory info for later comparison.
  PersistentMemoryAllocator::MemoryInfo meminfo0;
  allocator_->GetMemoryInfo(&meminfo0);
  EXPECT_EQ(TEST_MEMORY_SIZE, meminfo0.total);
  EXPECT_GT(meminfo0.total, meminfo0.free);

  // Validate allocation of test object and make sure it can be referenced
  // and all metadata looks correct.
  TestObject1* obj1 = allocator_->New<TestObject1>();
  ASSERT_TRUE(obj1);
  Reference block1 = allocator_->GetAsReference(obj1);
  ASSERT_NE(0U, block1);
  EXPECT_EQ(nullptr, allocator_->GetAsObject<TestObject2>(block1));
  size_t alloc_size_1 = 0;
  EXPECT_NE(nullptr,
            allocator_->GetAsObject<TestObject1>(block1, &alloc_size_1));
  EXPECT_LE(sizeof(TestObject1), alloc_size_1);
  EXPECT_GT(sizeof(TestObject1) + kAllocAlignment, alloc_size_1);
  PersistentMemoryAllocator::MemoryInfo meminfo1;
  allocator_->GetMemoryInfo(&meminfo1);
  EXPECT_EQ(meminfo0.total, meminfo1.total);
  EXPECT_GT(meminfo0.free, meminfo1.free);

  // Verify that pointers can be turned back into references and that invalid
  // addresses return null.
  char* memory1 = allocator_->GetAsArray<char>(block1, 1, 1);
  ASSERT_TRUE(memory1);
  EXPECT_EQ(block1, allocator_->GetAsReference(memory1, 0));
  EXPECT_EQ(block1, allocator_->GetAsReference(memory1, 1));
  EXPECT_EQ(0U, allocator_->GetAsReference(memory1, 2));
  EXPECT_EQ(0U, allocator_->GetAsReference(UNSAFE_TODO(memory1 + 1), 0));
  EXPECT_EQ(0U, allocator_->GetAsReference(UNSAFE_TODO(memory1 + 16), 0));
  EXPECT_EQ(0U, allocator_->GetAsReference(nullptr, 0));
  EXPECT_EQ(0U, allocator_->GetAsReference(&base_name, 0));

  // Ensure that the test-object can be made iterable.
  PersistentMemoryAllocator::Iterator iter1a(allocator_.get());
  EXPECT_EQ(0U, iter1a.GetLast());
  uint32_t type;
  EXPECT_EQ(0U, iter1a.GetNext(&type));
  allocator_->MakeIterable(block1);
  EXPECT_EQ(block1, iter1a.GetNext(&type));
  EXPECT_EQ(1U, type);
  EXPECT_EQ(block1, iter1a.GetLast());
  EXPECT_EQ(0U, iter1a.GetNext(&type));
  EXPECT_EQ(block1, iter1a.GetLast());

  // Create second test-object and ensure everything is good and it cannot
  // be confused with test-object of another type.
  TestObject2* obj2 = allocator_->New<TestObject2>();
  ASSERT_TRUE(obj2);
  Reference block2 = allocator_->GetAsReference(obj2);
  ASSERT_NE(0U, block2);
  EXPECT_EQ(nullptr, allocator_->GetAsObject<TestObject1>(block2));
  size_t alloc_size_2 = 0;
  EXPECT_NE(nullptr,
            allocator_->GetAsObject<TestObject2>(block2, &alloc_size_2));
  EXPECT_LE(sizeof(TestObject2), alloc_size_2);
  EXPECT_GT(sizeof(TestObject2) + kAllocAlignment, alloc_size_2);
  PersistentMemoryAllocator::MemoryInfo meminfo2;
  allocator_->GetMemoryInfo(&meminfo2);
  EXPECT_EQ(meminfo1.total, meminfo2.total);
  EXPECT_GT(meminfo1.free, meminfo2.free);

  // Ensure that second test-object can also be made iterable.
  allocator_->MakeIterable(obj2);
  EXPECT_EQ(block2, iter1a.GetNext(&type));
  EXPECT_EQ(2U, type);
  EXPECT_EQ(block2, iter1a.GetLast());
  EXPECT_EQ(0U, iter1a.GetNext(&type));
  EXPECT_EQ(block2, iter1a.GetLast());

  // Check that the iterator can be reset to the beginning.
  iter1a.Reset();
  EXPECT_EQ(0U, iter1a.GetLast());
  EXPECT_EQ(block1, iter1a.GetNext(&type));
  EXPECT_EQ(block1, iter1a.GetLast());
  EXPECT_EQ(block2, iter1a.GetNext(&type));
  EXPECT_EQ(block2, iter1a.GetLast());
  EXPECT_EQ(0U, iter1a.GetNext(&type));

  // Check that the iterator can be reset to an arbitrary location.
  iter1a.Reset(block1);
  EXPECT_EQ(block1, iter1a.GetLast());
  EXPECT_EQ(block2, iter1a.GetNext(&type));
  EXPECT_EQ(block2, iter1a.GetLast());
  EXPECT_EQ(0U, iter1a.GetNext(&type));

  // Check that iteration can begin after an arbitrary location.
  PersistentMemoryAllocator::Iterator iter1b(allocator_.get(), block1);
  EXPECT_EQ(block2, iter1b.GetNext(&type));
  EXPECT_EQ(0U, iter1b.GetNext(&type));

  // Ensure nothing has gone noticably wrong.
  EXPECT_FALSE(allocator_->IsFull());
  EXPECT_FALSE(allocator_->IsCorrupt());

  // Check the internal histogram record of used memory.
  allocator_->UpdateTrackingHistograms();
  std::unique_ptr<HistogramSamples> used_samples(
      allocator_->used_histogram_->SnapshotSamples());
  EXPECT_TRUE(used_samples);
  EXPECT_EQ(1, used_samples->TotalCount());

  // Check that an object's type can be changed.
  EXPECT_EQ(2U, allocator_->GetType(block2));
  allocator_->ChangeType(block2, 3, 2, false);
  EXPECT_EQ(3U, allocator_->GetType(block2));
  allocator_->New<TestObject2>(block2, 3, false);
  EXPECT_EQ(2U, allocator_->GetType(block2));

  // Create second allocator (read/write) using the same memory segment.
  std::unique_ptr<PersistentMemoryAllocator> allocator2(
      new PersistentMemoryAllocator(mem_segment_.data(), TEST_MEMORY_SIZE,
                                    TEST_MEMORY_PAGE, 0, "",
                                    PersistentMemoryAllocator::kReadWrite));
  EXPECT_EQ(TEST_ID, allocator2->Id());
  EXPECT_FALSE(allocator2->used_histogram_);

  // Ensure that iteration and access through second allocator works.
  PersistentMemoryAllocator::Iterator iter2(allocator2.get());
  EXPECT_EQ(block1, iter2.GetNext(&type));
  EXPECT_EQ(block2, iter2.GetNext(&type));
  EXPECT_EQ(0U, iter2.GetNext(&type));
  EXPECT_NE(nullptr, allocator2->GetAsObject<TestObject1>(block1));
  EXPECT_NE(nullptr, allocator2->GetAsObject<TestObject2>(block2));

  // Create a third allocator (read-only) using the same memory segment.
  std::unique_ptr<const PersistentMemoryAllocator> allocator3(
      new PersistentMemoryAllocator(mem_segment_.data(), TEST_MEMORY_SIZE,
                                    TEST_MEMORY_PAGE, 0, "",
                                    PersistentMemoryAllocator::kReadOnly));
  EXPECT_EQ(TEST_ID, allocator3->Id());
  EXPECT_FALSE(allocator3->used_histogram_);

  // Ensure that iteration and access through third allocator works.
  PersistentMemoryAllocator::Iterator iter3(allocator3.get());
  EXPECT_EQ(block1, iter3.GetNext(&type));
  EXPECT_EQ(block2, iter3.GetNext(&type));
  EXPECT_EQ(0U, iter3.GetNext(&type));
  EXPECT_NE(nullptr, allocator3->GetAsObject<TestObject1>(block1));
  EXPECT_NE(nullptr, allocator3->GetAsObject<TestObject2>(block2));
  EXPECT_NE(nullptr, allocator3->GetAsArray<uint32_t>(
                         block1, TestObject1::kPersistentTypeId, 1));

  // Ensure that GetNextOfType works.
  PersistentMemoryAllocator::Iterator iter1c(allocator_.get());
  EXPECT_EQ(block2, iter1c.GetNextOfType<TestObject2>());
  EXPECT_EQ(0U, iter1c.GetNextOfType(2));

  // Ensure that GetNextOfObject works.
  PersistentMemoryAllocator::Iterator iter1d(allocator_.get());
  EXPECT_EQ(obj2, iter1d.GetNextOfObject<TestObject2>());
  EXPECT_EQ(nullptr, iter1d.GetNextOfObject<TestObject2>());

  // Ensure that deleting an object works.
  allocator_->Delete(obj2);
  PersistentMemoryAllocator::Iterator iter1z(allocator_.get());
  EXPECT_EQ(nullptr, iter1z.GetNextOfObject<TestObject2>());

  // Ensure that the memory state can be set.
  allocator_->SetMemoryState(PersistentMemoryAllocator::MEMORY_DELETED);
  EXPECT_EQ(PersistentMemoryAllocator::MEMORY_DELETED,
            allocator_->GetMemoryState());
}

TEST_F(PersistentMemoryAllocatorTest, PageTest) {
  // This allocation will go into the first memory page.
  Reference block1 = allocator_->Allocate(TEST_MEMORY_PAGE / 2, 1);
  EXPECT_LT(0U, block1);
  EXPECT_GT(TEST_MEMORY_PAGE, block1);

  // This allocation won't fit in same page as previous block.
  Reference block2 =
      allocator_->Allocate(TEST_MEMORY_PAGE - 2 * kAllocAlignment, 2);
  EXPECT_EQ(TEST_MEMORY_PAGE, block2);

  // This allocation will also require a new page.
  Reference block3 = allocator_->Allocate(2 * kAllocAlignment + 99, 3);
  EXPECT_EQ(2U * TEST_MEMORY_PAGE, block3);
}

// A simple thread that takes an allocator and repeatedly allocates random-
// sized chunks from it until no more can be done.
class AllocatorThread : public SimpleThread {
 public:
  AllocatorThread(const std::string& name,
                  void* base,
                  uint32_t size,
                  uint32_t page_size)
      : SimpleThread(name, Options()),

        allocator_(base,
                   size,
                   page_size,
                   0,
                   "",
                   PersistentMemoryAllocator::kReadWrite) {}

  void Run() override {
    for (;;) {
      uint32_t size = RandIntInclusive(1, 99);
      uint32_t type = RandIntInclusive(100, 999);
      Reference block = allocator_.Allocate(size, type);
      if (!block) {
        break;
      }

      count_++;
      if (RandIntInclusive(0, 1)) {
        allocator_.MakeIterable(block);
        iterable_++;
      }
    }
  }

  unsigned iterable() { return iterable_; }
  unsigned count() { return count_; }

 private:
  unsigned count_ = 0;
  unsigned iterable_ = 0;
  PersistentMemoryAllocator allocator_;
};

// Test parallel allocation/iteration and ensure consistency across all
// instances.
TEST_F(PersistentMemoryAllocatorTest, ParallelismTest) {
  void* memory = mem_segment_.data();
  AllocatorThread t1("t1", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t2("t2", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t3("t3", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t4("t4", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t5("t5", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);

  t1.Start();
  t2.Start();
  t3.Start();
  t4.Start();
  t5.Start();

  unsigned last_count = 0;
  do {
    unsigned count = CountIterables();
    EXPECT_LE(last_count, count);
  } while (!allocator_->IsCorrupt() && !allocator_->IsFull());

  t1.Join();
  t2.Join();
  t3.Join();
  t4.Join();
  t5.Join();

  EXPECT_FALSE(allocator_->IsCorrupt());
  EXPECT_TRUE(allocator_->IsFull());
  EXPECT_EQ(CountIterables(), t1.iterable() + t2.iterable() + t3.iterable() +
                                  t4.iterable() + t5.iterable());
}

// A simple thread that makes all objects passed iterable.
class MakeIterableThread : public SimpleThread {
 public:
  MakeIterableThread(const std::string& name,
                     PersistentMemoryAllocator* allocator,
                     span<Reference> refs)
      : SimpleThread(name, Options()), allocator_(allocator), refs_(refs) {}

  void Run() override {
    for (Reference ref : refs_) {
      allocator_->MakeIterable(ref);
    }
  }

 private:
  raw_ptr<PersistentMemoryAllocator> allocator_;
  raw_span<Reference> refs_;
};

// Verifies that multiple threads making the same objects iterable doesn't cause
// any problems.
TEST_F(PersistentMemoryAllocatorTest, MakeIterableSameRefsTest) {
  std::vector<Reference> refs;

  // Fill up the allocator until it is full.
  Reference ref;
  while ((ref = allocator_->Allocate(/*size=*/1, /*type_id=*/0)) != 0) {
    refs.push_back(ref);
  }

  ASSERT_TRUE(allocator_->IsFull());
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Run two threads in parallel to make all objects in the allocator iterable.
  MakeIterableThread t1("t1", allocator_.get(), refs);
  MakeIterableThread t2("t2", allocator_.get(), refs);
  t1.Start();
  t2.Start();

  t1.Join();
  t2.Join();

  EXPECT_EQ(CountIterables(), refs.size());
}

// A simple thread that counts objects by iterating through an allocator.
class CounterThread : public SimpleThread {
 public:
  CounterThread(const std::string& name,
                PersistentMemoryAllocator::Iterator* iterator,
                Lock* lock,
                ConditionVariable* condition,
                bool* wake_up)
      : SimpleThread(name, Options()),
        iterator_(iterator),
        lock_(lock),
        condition_(condition),

        wake_up_(wake_up) {}

  CounterThread(const CounterThread&) = delete;
  CounterThread& operator=(const CounterThread&) = delete;

  void Run() override {
    // Wait so all threads can start at approximately the same time.
    // Best performance comes from releasing a single worker which then
    // releases the next, etc., etc.
    {
      AutoLock autolock(*lock_);

      // Before calling Wait(), make sure that the wake up condition
      // has not already passed.  Also, since spurious signal events
      // are possible, check the condition in a while loop to make
      // sure that the wake up condition is met when this thread
      // returns from the Wait().
      // See usage comments in src/base/synchronization/condition_variable.h.
      while (!*wake_up_) {
        condition_->Wait();
        condition_->Signal();
      }
    }

    uint32_t type;
    while (iterator_->GetNext(&type) != 0) {
      ++count_;
    }
  }

  unsigned count() { return count_; }

 private:
  raw_ptr<PersistentMemoryAllocator::Iterator> iterator_;
  raw_ptr<Lock> lock_;
  raw_ptr<ConditionVariable> condition_;
  unsigned count_ = 0;
  raw_ptr<bool> wake_up_;
};

// Ensure that parallel iteration returns the same number of objects as
// single-threaded iteration.
TEST_F(PersistentMemoryAllocatorTest, IteratorParallelismTest) {
  // Fill the memory segment with random allocations.
  unsigned iterable_count = 0;
  for (;;) {
    uint32_t size = RandIntInclusive(1, 99);
    uint32_t type = RandIntInclusive(100, 999);
    Reference block = allocator_->Allocate(size, type);
    if (!block) {
      break;
    }
    allocator_->MakeIterable(block);
    ++iterable_count;
  }
  EXPECT_FALSE(allocator_->IsCorrupt());
  EXPECT_TRUE(allocator_->IsFull());
  EXPECT_EQ(iterable_count, CountIterables());

  PersistentMemoryAllocator::Iterator iter(allocator_.get());
  Lock lock;
  ConditionVariable condition(&lock);
  bool wake_up = false;

  CounterThread t1("t1", &iter, &lock, &condition, &wake_up);
  CounterThread t2("t2", &iter, &lock, &condition, &wake_up);
  CounterThread t3("t3", &iter, &lock, &condition, &wake_up);
  CounterThread t4("t4", &iter, &lock, &condition, &wake_up);
  CounterThread t5("t5", &iter, &lock, &condition, &wake_up);

  t1.Start();
  t2.Start();
  t3.Start();
  t4.Start();
  t5.Start();

  // Take the lock and set the wake up condition to true.  This helps to
  // avoid a race condition where the Signal() event is called before
  // all the threads have reached the Wait() and thus never get woken up.
  {
    AutoLock autolock(lock);
    wake_up = true;
  }

  // This will release all the waiting threads.
  condition.Signal();

  t1.Join();
  t2.Join();
  t3.Join();
  t4.Join();
  t5.Join();

  EXPECT_EQ(iterable_count,
            t1.count() + t2.count() + t3.count() + t4.count() + t5.count());

#if 0
  // These ensure that the threads don't run sequentially. It shouldn't be
  // enabled in general because it could lead to a flaky test if it happens
  // simply by chance but it is useful during development to ensure that the
  // test is working correctly.
  EXPECT_NE(iterable_count, t1.count());
  EXPECT_NE(iterable_count, t2.count());
  EXPECT_NE(iterable_count, t3.count());
  EXPECT_NE(iterable_count, t4.count());
  EXPECT_NE(iterable_count, t5.count());
#endif
}

TEST_F(PersistentMemoryAllocatorTest, DelayedAllocationTest) {
  std::atomic<Reference> ref1, ref2;
  ref1.store(0, std::memory_order_relaxed);
  ref2.store(0, std::memory_order_relaxed);
  DelayedPersistentAllocation da1(allocator_.get(), &ref1, 1001u, 100u);
  DelayedPersistentAllocation da2a(allocator_.get(), &ref2, 2002u, 200u, 0u);
  DelayedPersistentAllocation da2b(allocator_.get(), &ref2, 2002u, 200u, 5u);
  DelayedPersistentAllocation da2c(allocator_.get(), &ref2, 2002u, 200u, 8u);
  DelayedPersistentAllocation da2d(allocator_.get(), &ref2, 2002u, 200u, 13u);

  // Nothing should yet have been allocated.
  uint32_t type;
  PersistentMemoryAllocator::Iterator iter(allocator_.get());
  EXPECT_EQ(0U, iter.GetNext(&type));

  // Do first delayed allocation and check that a new persistent object exists.
  EXPECT_EQ(0U, da1.reference());
  span<uint8_t> mem1 = da1.Get<uint8_t>();
  ASSERT_FALSE(mem1.empty());
  EXPECT_NE(0U, da1.reference());
  EXPECT_EQ(allocator_->GetAsReference(mem1.data(), 1001u),
            ref1.load(std::memory_order_relaxed));
  allocator_->MakeIterable(da1.reference());
  EXPECT_NE(0U, iter.GetNext(&type));
  EXPECT_EQ(1001U, type);
  EXPECT_EQ(0U, iter.GetNext(&type));

  // Do second delayed allocation and check.
  span<uint8_t> mem2a = da2a.Get<uint8_t>();
  ASSERT_EQ(mem2a.size(), 200u);
  EXPECT_EQ(allocator_->GetAsReference(mem2a.data(), 2002u),
            ref2.load(std::memory_order_relaxed));
  allocator_->MakeIterable(da2a.reference());
  EXPECT_NE(0U, iter.GetNext(&type));
  EXPECT_EQ(2002U, type);
  EXPECT_EQ(0U, iter.GetNext(&type));

  // Third allocation should just return offset into second allocation.
  span<uint8_t> mem2b = da2b.Get<uint8_t>();
  ASSERT_EQ(mem2b.size(), 200u - 5u);
  allocator_->MakeIterable(da2b.reference());
  EXPECT_EQ(0U, iter.GetNext(&type));
  EXPECT_EQ(reinterpret_cast<uintptr_t>(mem2a.data()) + 5u,
            reinterpret_cast<uintptr_t>(mem2b.data()));

  // Test Get<>() with a larger type than uint8_t, which gives us another
  // span into the second allocation.
  span<uint32_t> mem2c = da2c.Get<uint32_t>();
  ASSERT_EQ(mem2c.size(), (200u - 8u) / sizeof(uint32_t));
  allocator_->MakeIterable(da2c.reference());
  EXPECT_EQ(0U, iter.GetNext(&type));
  EXPECT_EQ(reinterpret_cast<uintptr_t>(mem2a.data()) + 8u,
            reinterpret_cast<uintptr_t>(mem2c.data()));

  // This allocation offset is misaligned for the uint32_t type, so it should
  // not succeed.
  EXPECT_CHECK_DEATH(da2d.Get<uint32_t>());
}

// This test doesn't verify anything other than it doesn't crash. Its goal
// is to find coding errors that aren't otherwise tested for, much like a
// "fuzzer" would.
// This test is suppsoed to fail on TSAN bot (crbug.com/579867).
#if defined(THREAD_SANITIZER)
#define MAYBE_CorruptionTest DISABLED_CorruptionTest
#else
#define MAYBE_CorruptionTest CorruptionTest
#endif
TEST_F(PersistentMemoryAllocatorTest, MAYBE_CorruptionTest) {
  char* memory = mem_segment_.data();
  AllocatorThread t1("t1", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t2("t2", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t3("t3", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t4("t4", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);
  AllocatorThread t5("t5", memory, TEST_MEMORY_SIZE, TEST_MEMORY_PAGE);

  t1.Start();
  t2.Start();
  t3.Start();
  t4.Start();
  t5.Start();

  do {
    size_t offset = RandIntInclusive(0, TEST_MEMORY_SIZE - 1);
    char value = RandIntInclusive(0, 255);
    UNSAFE_TODO(memory[offset]) = value;
  } while (!allocator_->IsCorrupt() && !allocator_->IsFull());

  t1.Join();
  t2.Join();
  t3.Join();
  t4.Join();
  t5.Join();

  CountIterables();
}

// Attempt to cause crashes or loops by expressly creating dangerous conditions.
TEST_F(PersistentMemoryAllocatorTest, MaliciousTest) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  Reference block4 = allocator_->Allocate(sizeof(TestObject1), 3);
  Reference block5 = allocator_->Allocate(sizeof(TestObject1), 3);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  allocator_->MakeIterable(block3);
  allocator_->MakeIterable(block4);
  allocator_->MakeIterable(block5);
  EXPECT_EQ(5U, CountIterables());
  EXPECT_FALSE(allocator_->IsCorrupt());

  // Create loop in iterable list and ensure it doesn't hang. The return value
  // from CountIterables() in these cases is unpredictable. If there is a
  // failure, the call will hang and the test killed for taking too long.
  uint32_t* header4 = (uint32_t*)(UNSAFE_TODO(mem_segment_.data() + block4));
  EXPECT_EQ(block5, UNSAFE_TODO(header4[3]));
  UNSAFE_TODO(header4[3]) = block4;
  CountIterables();  // loop: 1-2-3-4-4
  EXPECT_TRUE(allocator_->IsCorrupt());

  // Test where loop goes back to previous block.
  UNSAFE_TODO(header4[3]) = block3;
  CountIterables();  // loop: 1-2-3-4-3

  // Test where loop goes back to the beginning.
  UNSAFE_TODO(header4[3]) = block1;
  CountIterables();  // loop: 1-2-3-4-1

  // Test where a block header has an unaligned or header-only size.
  uint32_t* header1 =
      reinterpret_cast<uint32_t*>(UNSAFE_TODO(mem_segment_.data() + block1));
  const uint32_t original_size1 = *header1;
  *header1 = 21;  // Not a multiple of kAllocAlignment (8).
  EXPECT_EQ(nullptr, allocator_->GetAsObject<TestObject1>(block1));
  EXPECT_EQ(nullptr, allocator_->GetAsArray<char>(
                         block1, 1, PersistentMemoryAllocator::kSizeAny));
  EXPECT_EQ(0U, allocator_->GetType(block1));

  *header1 = 16;  // Equal to sizeof(BlockHeader), zero data bytes.
  EXPECT_EQ(nullptr, allocator_->GetAsArray<char>(
                         block1, 1, PersistentMemoryAllocator::kSizeAny));
  EXPECT_EQ(0U, allocator_->GetType(block1));
  *header1 = original_size1;
}

TEST_F(PersistentMemoryAllocatorTest, MakeIterableSelfCycleDoesNotHang) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  ASSERT_NE(0U, block3);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Corrupt the tail block's `next` pointer (4th uint32_t of BlockHeader) into
  // a self-cycle: `tailptr = block2`, `block2->next = block2`.
  WriteUint32At(block2 + kNextOffset, block2);

  allocator_->MakeIterable(block3);
  EXPECT_TRUE(allocator_->IsCorrupt());
}

TEST_F(PersistentMemoryAllocatorTest, MakeIterableMultiNodeCycleDoesNotHang) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  ASSERT_NE(0U, block3);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Corrupt the tail block's `next` pointer to point back to `block1`, creating
  // a 2-node cycle (`block1 -> block2 -> block1`) reachable from `tailptr`.
  WriteUint32At(block2 + kNextOffset, block1);

  allocator_->MakeIterable(block3);
  EXPECT_TRUE(allocator_->IsCorrupt());
}

TEST_F(PersistentMemoryAllocatorTest, MakeIterableTailPointsToRefSetsCorrupt) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  allocator_->MakeIterable(block1);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Corrupt `SharedMetadata::tailptr` to point to `block2` before
  // `MakeIterable(block2)`.
  ASSERT_EQ(block1, ReadUint32At(kTailPtrOffset));
  WriteUint32At(kTailPtrOffset, block2);

  allocator_->MakeIterable(block2);
  EXPECT_TRUE(allocator_->IsCorrupt());

  // `block2->next` must not have been linked to itself.
  EXPECT_NE(block2, ReadUint32At(block2 + kNextOffset));
}

TEST_F(PersistentMemoryAllocatorTest,
       MakeIterableTailNextPointsToRefSetsCorrupt) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  allocator_->MakeIterable(block1);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Corrupt `block1->next` to pre-link `block2` before `MakeIterable(block2)`.
  WriteUint32At(block1 + kNextOffset, block2);

  allocator_->MakeIterable(block2);
  EXPECT_TRUE(allocator_->IsCorrupt());

  // `block2->next` must not have been linked to itself.
  EXPECT_NE(block2, ReadUint32At(block2 + kNextOffset));
}

TEST_F(PersistentMemoryAllocatorTest,
       MakeIterableZeroNextSetsCorruptWithoutClobberingTailptr) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  ASSERT_NE(0U, block3);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Zero `block2->next` (`kReferenceNull`) and verify MakeIterable() detects
  // corruption without clobbering `SharedMetadata::tailptr` to 0.
  WriteUint32At(block2 + kNextOffset,
                PersistentMemoryAllocator::kReferenceNull);

  allocator_->MakeIterable(block3);
  EXPECT_TRUE(allocator_->IsCorrupt());
  EXPECT_EQ(block2, ReadUint32At(kTailPtrOffset));
}

TEST_F(PersistentMemoryAllocatorTest,
       MakeIterableCycleWithCorruptFreeptrDoesNotHang) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  ASSERT_NE(0U, block3);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Corrupt `block2->next` into a 2-node cycle and bump `freeptr` to
  // UINT32_MAX; cycle detection must still terminate immediately.
  ASSERT_EQ(allocator_->used(), ReadUint32At(kFreePtrOffset));
  WriteUint32At(kFreePtrOffset, std::numeric_limits<uint32_t>::max());
  WriteUint32At(block2 + kNextOffset, block1);

  allocator_->MakeIterable(block3);
  EXPECT_TRUE(allocator_->IsCorrupt());
}

TEST_F(PersistentMemoryAllocatorTest,
       MakeIterableLaggingTailptrAdvancesCleanly) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  Reference block4 = allocator_->Allocate(sizeof(TestObject1), 4);
  Reference block5 = allocator_->Allocate(sizeof(TestObject1), 5);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  ASSERT_NE(0U, block3);
  ASSERT_NE(0U, block4);
  ASSERT_NE(0U, block5);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  allocator_->MakeIterable(block3);
  allocator_->MakeIterable(block4);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Rewind `SharedMetadata::tailptr` to `block1` to simulate a lagging tail
  // pointer across multiple nodes and `cycle_power` doublings.
  ASSERT_EQ(block4, ReadUint32At(kTailPtrOffset));
  WriteUint32At(kTailPtrOffset, block1);

  allocator_->MakeIterable(block5);
  EXPECT_FALSE(allocator_->IsCorrupt());
  EXPECT_EQ(block5, ReadUint32At(kTailPtrOffset));
  EXPECT_EQ(5U, CountIterables());
}

TEST_F(PersistentMemoryAllocatorTest, MakeIterableIterationCapTriggersCorrupt) {
  Reference block1 = allocator_->Allocate(sizeof(TestObject1), 1);
  Reference block2 = allocator_->Allocate(sizeof(TestObject1), 2);
  Reference block3 = allocator_->Allocate(sizeof(TestObject1), 3);
  Reference block4 = allocator_->Allocate(sizeof(TestObject1), 4);
  ASSERT_NE(0U, block1);
  ASSERT_NE(0U, block2);
  ASSERT_NE(0U, block3);
  ASSERT_NE(0U, block4);
  allocator_->MakeIterable(block1);
  allocator_->MakeIterable(block2);
  allocator_->MakeIterable(block3);
  ASSERT_FALSE(allocator_->IsCorrupt());

  // Rewind `tailptr` on an acyclic chain and zero `freeptr` so `MakeIterable()`
  // hits the `iterations >= max_records` cap without hitting cycle detection.
  ASSERT_EQ(allocator_->used(), ReadUint32At(kFreePtrOffset));
  WriteUint32At(kFreePtrOffset, 0);

  ASSERT_EQ(block3, ReadUint32At(kTailPtrOffset));
  WriteUint32At(kTailPtrOffset, block1);

  allocator_->MakeIterable(block4);
  EXPECT_TRUE(allocator_->IsCorrupt());
}

// Constructing a kReadWrite allocator with 64 <= size < 80 (large enough for
// SharedMetadata, too small for a following BlockHeader) must not read past
// the end of the buffer.
TEST_F(PersistentMemoryAllocatorTest, SmallReadWriteSegment) {
  // Use exact-size uint64_t heap arrays so both kAllocAlignment (8 bytes) and
  // ASan redzones immediately after the segment are guaranteed.
  for (size_t size : {size_t{64}, size_t{72}}) {
    SCOPED_TRACE(StringPrintf("size=%zu", size));
    ASSERT_EQ(0U, size % sizeof(uint64_t));

    // Clean (zeroed) segment initializes without reading out of bounds.
    auto clean_buffer = HeapArray<uint64_t>::WithSize(size / sizeof(uint64_t));
    ASSERT_TRUE(PersistentMemoryAllocator::IsMemoryAcceptable(
        clean_buffer.data(), size, /*page_size=*/0, /*readonly=*/false));
    PersistentMemoryAllocator clean_allocator(
        clean_buffer.data(), size, /*page_size=*/0, TEST_ID, "",
        PersistentMemoryAllocator::kReadWrite);
    EXPECT_FALSE(clean_allocator.IsCorrupt());
    EXPECT_EQ(TEST_ID, clean_allocator.Id());
    EXPECT_EQ(PersistentMemoryAllocator::MEMORY_INITIALIZED,
              clean_allocator.GetMemoryState());
    EXPECT_EQ(0U, clean_allocator.Allocate(1, 1));
    EXPECT_TRUE(clean_allocator.IsFull());
    PersistentMemoryAllocator::MemoryInfo meminfo;
    clean_allocator.GetMemoryInfo(&meminfo);
    EXPECT_EQ(size, meminfo.total);
    EXPECT_EQ(0U, meminfo.free);
    PersistentMemoryAllocator::Iterator iter(&clean_allocator);
    uint32_t type = 0;
    EXPECT_EQ(0U, iter.GetNext(&type));

    // Clean segment with a non-empty name fails to allocate the name cleanly
    // without corruption or out-of-bounds access.
    auto named_buffer = HeapArray<uint64_t>::WithSize(size / sizeof(uint64_t));
    PersistentMemoryAllocator named_allocator(
        named_buffer.data(), size, /*page_size=*/0, TEST_ID, "Name",
        PersistentMemoryAllocator::kReadWrite);
    EXPECT_FALSE(named_allocator.IsCorrupt());
    EXPECT_TRUE(named_allocator.IsFull());
    EXPECT_TRUE(named_allocator.Name().empty());

    // Dirty metadata is still detected as corrupt without reading out of
    // bounds.
    auto dirty_buffer = HeapArray<uint64_t>::WithSize(size / sizeof(uint64_t));
    dirty_buffer[0] = 1;
    PersistentMemoryAllocator dirty_allocator(
        dirty_buffer.data(), size, /*page_size=*/0, TEST_ID, "",
        PersistentMemoryAllocator::kReadWrite);
    EXPECT_TRUE(dirty_allocator.IsCorrupt());
  }

  // At 80 bytes (sizeof(SharedMetadata) + sizeof(BlockHeader)), non-zero bytes
  // in the first block header must still mark the allocator as corrupt.
  constexpr size_t kMinSizeWithFirstBlock = 80;
  auto dirty_first_block =
      HeapArray<uint64_t>::WithSize(kMinSizeWithFirstBlock / sizeof(uint64_t));
  dirty_first_block[8] = 1;  // Byte offset 64 (first BlockHeader).
  PersistentMemoryAllocator allocator(
      dirty_first_block.data(), kMinSizeWithFirstBlock, /*page_size=*/0,
      TEST_ID, "", PersistentMemoryAllocator::kReadWrite);
  EXPECT_TRUE(allocator.IsCorrupt());
}

namespace {

struct AtomicLoadTestValues {
  static constexpr uint32_t kPersistentTypeId = 42;
  static constexpr size_t kExpectedInstanceSize = 24;
  uint64_t u64;
  int32_t i32;
  uint32_t u32;
  char ch;
  char padding[7];
};
static_assert(sizeof(AtomicLoadTestValues) ==
              AtomicLoadTestValues::kExpectedInstanceSize);

}  // namespace

TEST_F(PersistentMemoryAllocatorTest, AtomicLoadHelpers) {
  AtomicLoadTestValues* values = allocator_->New<AtomicLoadTestValues>();
  ASSERT_TRUE(values);
  values->u64 = 0x0123456789ABCDEFull;
  values->i32 = -123456789;
  values->u32 = 0xDEADBEEFu;
  values->ch = 'Z';

  EXPECT_EQ('Z', PersistentMemoryAllocator::AtomicLoadRelaxed(values->ch));
  EXPECT_EQ(-123456789,
            PersistentMemoryAllocator::AtomicLoadRelaxed(values->i32));
  EXPECT_EQ(0xDEADBEEFu,
            PersistentMemoryAllocator::AtomicLoadRelaxed(values->u32));
  EXPECT_EQ(
      0x0123456789ABCDEFull,
      PersistentMemoryAllocator::AtomicLoadPossiblyTearing64(values->u64));

  const AtomicLoadTestValues& const_values = *values;
  EXPECT_EQ('Z', PersistentMemoryAllocator::AtomicLoadRelaxed(const_values.ch));
  EXPECT_EQ(-123456789,
            PersistentMemoryAllocator::AtomicLoadRelaxed(const_values.i32));
  EXPECT_EQ(0xDEADBEEFu,
            PersistentMemoryAllocator::AtomicLoadRelaxed(const_values.u32));
  EXPECT_EQ(
      0x0123456789ABCDEFull,
      PersistentMemoryAllocator::AtomicLoadPossiblyTearing64(const_values.u64));
}

TEST_F(PersistentMemoryAllocatorTest, GetAsArrayOverflow) {
  Reference block = allocator_->Allocate(sizeof(uint32_t) * 4, 1);
  ASSERT_NE(0U, block);

  const PersistentMemoryAllocator* const_allocator = allocator_.get();

  // Valid request succeeds.
  EXPECT_NE(nullptr, allocator_->GetAsArray<uint32_t>(block, 1, 4));
  EXPECT_NE(nullptr, const_allocator->GetAsArray<uint32_t>(block, 1, 4));

  // Multiplication overflow in `count * sizeof(T)` must fail rather than wrap
  // to zero or a small byte count that fits within the block.
  constexpr size_t kOverflowToZeroUint32Count =
      std::numeric_limits<size_t>::max() / sizeof(uint32_t) + 1;
  EXPECT_EQ(nullptr, allocator_->GetAsArray<uint32_t>(
                         block, 1, kOverflowToZeroUint32Count));
  EXPECT_EQ(nullptr, const_allocator->GetAsArray<uint32_t>(
                         block, 1, kOverflowToZeroUint32Count));

  constexpr size_t kOverflowUint32Count =
      std::numeric_limits<size_t>::max() / sizeof(uint32_t) + 2;
  EXPECT_EQ(nullptr,
            allocator_->GetAsArray<uint32_t>(block, 1, kOverflowUint32Count));
  EXPECT_EQ(nullptr, const_allocator->GetAsArray<uint32_t>(
                         block, 1, kOverflowUint32Count));

  constexpr size_t kOverflowUint64Count =
      std::numeric_limits<size_t>::max() / sizeof(uint64_t) + 2;
  EXPECT_EQ(nullptr,
            allocator_->GetAsArray<uint64_t>(block, 1, kOverflowUint64Count));
  EXPECT_EQ(nullptr, const_allocator->GetAsArray<uint64_t>(
                         block, 1, kOverflowUint64Count));

  // Addition overflow in `size + sizeof(BlockHeader)` inside GetBlock must fail
  // even when `count * sizeof(T)` itself does not overflow.
  constexpr size_t kNearMaxBytes = std::numeric_limits<size_t>::max() - 8;
  EXPECT_EQ(nullptr, allocator_->GetAsArray<char>(block, 1, kNearMaxBytes));
  EXPECT_EQ(nullptr,
            const_allocator->GetAsArray<char>(block, 1, kNearMaxBytes));
  EXPECT_EQ(nullptr, allocator_->GetAsArray<char>(
                         block, 1, std::numeric_limits<size_t>::max()));
  EXPECT_EQ(nullptr, const_allocator->GetAsArray<char>(
                         block, 1, std::numeric_limits<size_t>::max()));

  constexpr size_t kMaxExactUint64Count =
      std::numeric_limits<size_t>::max() / sizeof(uint64_t);
  EXPECT_EQ(nullptr,
            allocator_->GetAsArray<uint64_t>(block, 1, kMaxExactUint64Count));
  EXPECT_EQ(nullptr, const_allocator->GetAsArray<uint64_t>(
                         block, 1, kMaxExactUint64Count));

  EXPECT_FALSE(allocator_->IsCorrupt());
}

TEST_F(PersistentMemoryAllocatorTest, GetMemoryInfoClampsCorruptFreeptr) {
  Reference block = allocator_->Allocate(sizeof(TestObject1), 1);
  ASSERT_NE(0U, block);

  // `freeptr` sits at byte offset 40 in SharedMetadata.
  auto* freeptr = reinterpret_cast<volatile std::atomic<uint32_t>*>(
      mem_segment_.subspan(40, sizeof(uint32_t)).data());
  const uint32_t original_freeptr = freeptr->load(std::memory_order_relaxed);
  ASSERT_EQ(allocator_->used(), original_freeptr);

  for (uint32_t test_freeptr :
       {TEST_MEMORY_SIZE - 8, TEST_MEMORY_SIZE, TEST_MEMORY_SIZE + 8,
        TEST_MEMORY_SIZE * 2, std::numeric_limits<uint32_t>::max()}) {
    SCOPED_TRACE(StringPrintf("freeptr=%u", test_freeptr));
    freeptr->store(test_freeptr, std::memory_order_relaxed);
    PersistentMemoryAllocator::MemoryInfo meminfo;
    allocator_->GetMemoryInfo(&meminfo);
    EXPECT_EQ(TEST_MEMORY_SIZE, meminfo.total);
    EXPECT_EQ(0U, meminfo.free);
  }

  // Verify UpdateTrackingHistograms() does not underflow when freeptr exceeds
  // mem_size_ on either 32-bit or 64-bit builds. Use a dedicated histogram name
  // so this test does not affect AllocateAndIterate under --gtest_shuffle.
  allocator_->CreateTrackingHistograms("CorruptFreeptrTest");
  ASSERT_TRUE(GetUsedHistogram());
  const HistogramBase::Count32 count_before =
      GetUsedHistogram()->SnapshotSamples()->GetCount(100);
  for (uint32_t corrupt_freeptr :
       {TEST_MEMORY_SIZE * 2, std::numeric_limits<uint32_t>::max()}) {
    freeptr->store(corrupt_freeptr, std::memory_order_relaxed);
    allocator_->UpdateTrackingHistograms();
  }
  std::unique_ptr<HistogramSamples> used_samples =
      GetUsedHistogram()->SnapshotSamples();
  ASSERT_TRUE(used_samples);
  EXPECT_EQ(count_before + 2, used_samples->GetCount(100));

  freeptr->store(original_freeptr, std::memory_order_relaxed);
}

TEST_F(PersistentMemoryAllocatorTest, CorruptMetadataOnAttachAndAllocate) {
  // Corrupt SharedMetadata::size (byte offset 4) to 0 and verify attaching in
  // read-write mode marks the allocator corrupt without clobbering `mem_size_`
  // to 0 or dividing by zero in UpdateTrackingHistograms().
  auto* meta_size = reinterpret_cast<volatile std::atomic<uint32_t>*>(
      mem_segment_.subspan(4, sizeof(uint32_t)).data());
  const uint32_t original_size = meta_size->load(std::memory_order_relaxed);
  ASSERT_EQ(TEST_MEMORY_SIZE, original_size);
  meta_size->store(0, std::memory_order_relaxed);
  {
    PersistentMemoryAllocator attached(
        mem_segment_.data(), TEST_MEMORY_SIZE, TEST_MEMORY_PAGE, 0, "",
        PersistentMemoryAllocator::kReadWriteExisting);
    EXPECT_TRUE(attached.IsCorrupt());
    EXPECT_EQ(TEST_MEMORY_SIZE, attached.size());
    EXPECT_EQ(0U, attached.Allocate(sizeof(TestObject1), 1));
    attached.CreateTrackingHistograms("CorruptAttachSizeTest");
    attached.UpdateTrackingHistograms();
  }
  meta_size->store(original_size, std::memory_order_relaxed);

  // Corrupt SharedMetadata::page_size (byte offset 8) to 0 and verify attaching
  // marks the allocator corrupt without clobbering `mem_page_` to 0.
  auto* meta_page_size = reinterpret_cast<volatile std::atomic<uint32_t>*>(
      mem_segment_.subspan(8, sizeof(uint32_t)).data());
  const uint32_t original_page_size =
      meta_page_size->load(std::memory_order_relaxed);
  ASSERT_EQ(TEST_MEMORY_PAGE, original_page_size);
  meta_page_size->store(0, std::memory_order_relaxed);
  {
    PersistentMemoryAllocator attached(
        mem_segment_.data(), TEST_MEMORY_SIZE, TEST_MEMORY_PAGE, 0, "",
        PersistentMemoryAllocator::kReadWriteExisting);
    EXPECT_TRUE(attached.IsCorrupt());
    EXPECT_EQ(TEST_MEMORY_PAGE, attached.page_size());
    EXPECT_EQ(0U, attached.Allocate(sizeof(TestObject1), 1));
  }
  meta_page_size->store(original_page_size, std::memory_order_relaxed);

  // Corrupt SharedMetadata::freeptr (byte offset 40) near UINT32_MAX and verify
  // Allocate() rejects it as corrupt without wrapping `freeptr + size` on
  // 32-bit platforms.
  auto* freeptr = reinterpret_cast<volatile std::atomic<uint32_t>*>(
      mem_segment_.subspan(40, sizeof(uint32_t)).data());
  const uint32_t original_freeptr = freeptr->load(std::memory_order_relaxed);
  freeptr->store(std::numeric_limits<uint32_t>::max() - 16,
                 std::memory_order_relaxed);
  EXPECT_EQ(0U, allocator_->Allocate(24, 1));
  EXPECT_TRUE(allocator_->IsCorrupt());
  freeptr->store(original_freeptr, std::memory_order_relaxed);
}

//----- LocalPersistentMemoryAllocator -----------------------------------------

TEST(LocalPersistentMemoryAllocatorTest, CreationTest) {
  LocalPersistentMemoryAllocator allocator(TEST_MEMORY_SIZE, 42, "");
  EXPECT_EQ(42U, allocator.Id());
  EXPECT_NE(0U, allocator.Allocate(24, 1));
  EXPECT_FALSE(allocator.IsFull());
  EXPECT_FALSE(allocator.IsCorrupt());
}

//----- {Writable,ReadOnly}SharedPersistentMemoryAllocator ---------------------

TEST(SharedPersistentMemoryAllocatorTest, CreationTest) {
  base::WritableSharedMemoryRegion rw_region =
      base::WritableSharedMemoryRegion::Create(TEST_MEMORY_SIZE);
  ASSERT_TRUE(rw_region.IsValid());

  PersistentMemoryAllocator::MemoryInfo meminfo1;
  Reference r123, r456, r789;
  {
    base::WritableSharedMemoryMapping mapping = rw_region.Map();
    ASSERT_TRUE(mapping.IsValid());
    WritableSharedPersistentMemoryAllocator local(std::move(mapping), TEST_ID,
                                                  "");
    EXPECT_FALSE(local.IsReadonly());
    r123 = local.Allocate(123, 123);
    r456 = local.Allocate(456, 456);
    r789 = local.Allocate(789, 789);
    local.MakeIterable(r123);
    local.ChangeType(r456, 654, 456, false);
    local.MakeIterable(r789);
    local.GetMemoryInfo(&meminfo1);
    EXPECT_FALSE(local.IsFull());
    EXPECT_FALSE(local.IsCorrupt());
  }

  // Create writable and read-only mappings of the same region.
  base::WritableSharedMemoryMapping rw_mapping = rw_region.Map();
  ASSERT_TRUE(rw_mapping.IsValid());
  base::ReadOnlySharedMemoryRegion ro_region =
      base::WritableSharedMemoryRegion::ConvertToReadOnly(std::move(rw_region));
  ASSERT_TRUE(ro_region.IsValid());
  base::ReadOnlySharedMemoryMapping ro_mapping = ro_region.Map();
  ASSERT_TRUE(ro_mapping.IsValid());

  // Read-only test.
  ReadOnlySharedPersistentMemoryAllocator shalloc2(std::move(ro_mapping), 0,
                                                   "");
  EXPECT_TRUE(shalloc2.IsReadonly());
  EXPECT_EQ(TEST_ID, shalloc2.Id());
  EXPECT_FALSE(shalloc2.IsFull());
  EXPECT_FALSE(shalloc2.IsCorrupt());

  PersistentMemoryAllocator::Iterator iter2(&shalloc2);
  uint32_t type;
  EXPECT_EQ(r123, iter2.GetNext(&type));
  EXPECT_EQ(r789, iter2.GetNext(&type));
  EXPECT_EQ(0U, iter2.GetNext(&type));

  EXPECT_EQ(123U, shalloc2.GetType(r123));
  EXPECT_EQ(654U, shalloc2.GetType(r456));
  EXPECT_EQ(789U, shalloc2.GetType(r789));

  PersistentMemoryAllocator::MemoryInfo meminfo2;
  shalloc2.GetMemoryInfo(&meminfo2);
  EXPECT_EQ(meminfo1.total, meminfo2.total);
  EXPECT_EQ(meminfo1.free, meminfo2.free);

  // Read/write test.
  WritableSharedPersistentMemoryAllocator shalloc3(std::move(rw_mapping), 0,
                                                   "");
  EXPECT_FALSE(shalloc3.IsReadonly());
  EXPECT_EQ(TEST_ID, shalloc3.Id());
  EXPECT_FALSE(shalloc3.IsFull());
  EXPECT_FALSE(shalloc3.IsCorrupt());

  PersistentMemoryAllocator::Iterator iter3(&shalloc3);
  EXPECT_EQ(r123, iter3.GetNext(&type));
  EXPECT_EQ(r789, iter3.GetNext(&type));
  EXPECT_EQ(0U, iter3.GetNext(&type));

  EXPECT_EQ(123U, shalloc3.GetType(r123));
  EXPECT_EQ(654U, shalloc3.GetType(r456));
  EXPECT_EQ(789U, shalloc3.GetType(r789));

  PersistentMemoryAllocator::MemoryInfo meminfo3;
  shalloc3.GetMemoryInfo(&meminfo3);
  EXPECT_EQ(meminfo1.total, meminfo3.total);
  EXPECT_EQ(meminfo1.free, meminfo3.free);

  // Interconnectivity test.
  Reference obj = shalloc3.Allocate(42, 42);
  ASSERT_TRUE(obj);
  shalloc3.MakeIterable(obj);
  EXPECT_EQ(obj, iter2.GetNext(&type));
  EXPECT_EQ(42U, type);

  // Clear-on-change test.
  Reference data_ref = shalloc3.Allocate(sizeof(int) * 4, 911);
  int* data = shalloc3.GetAsArray<int>(data_ref, 911, 4);
  ASSERT_TRUE(data);
  data[0] = 0;
  UNSAFE_TODO(data[1]) = 1;
  UNSAFE_TODO(data[2]) = 2;
  UNSAFE_TODO(data[3]) = 3;
  ASSERT_TRUE(shalloc3.ChangeType(data_ref, 119, 911, false));
  EXPECT_EQ(0, data[0]);
  EXPECT_EQ(1, UNSAFE_TODO(data[1]));
  EXPECT_EQ(2, UNSAFE_TODO(data[2]));
  EXPECT_EQ(3, UNSAFE_TODO(data[3]));
  ASSERT_TRUE(shalloc3.ChangeType(data_ref, 191, 119, true));
  EXPECT_EQ(0, data[0]);
  EXPECT_EQ(0, UNSAFE_TODO(data[1]));
  EXPECT_EQ(0, UNSAFE_TODO(data[2]));
  EXPECT_EQ(0, UNSAFE_TODO(data[3]));
}

//----- FilePersistentMemoryAllocator ------------------------------------------

TEST(FilePersistentMemoryAllocatorTest, CreationTest) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("persistent_memory");

  PersistentMemoryAllocator::MemoryInfo meminfo1;
  Reference r123, r456, r789;
  {
    LocalPersistentMemoryAllocator local(TEST_MEMORY_SIZE, TEST_ID, "");
    EXPECT_FALSE(local.IsReadonly());
    r123 = local.Allocate(123, 123);
    r456 = local.Allocate(456, 456);
    r789 = local.Allocate(789, 789);
    local.MakeIterable(r123);
    local.ChangeType(r456, 654, 456, false);
    local.MakeIterable(r789);
    local.GetMemoryInfo(&meminfo1);
    EXPECT_FALSE(local.IsFull());
    EXPECT_FALSE(local.IsCorrupt());
    File writer(file_path, File::FLAG_CREATE | File::FLAG_WRITE);
    ASSERT_TRUE(writer.IsValid());
    ASSERT_TRUE(writer.Write(0, local.bytes().first(local.used())).has_value());
  }

  auto mmfile = std::make_unique<MemoryMappedFile>();
  ASSERT_TRUE(mmfile->Initialize(file_path));
  EXPECT_TRUE(mmfile->IsValid());
  const size_t mmlength = mmfile->bytes().size();
  EXPECT_GE(meminfo1.total, mmlength);

  FilePersistentMemoryAllocator file(std::move(mmfile), 0, 0, "",
                                     FilePersistentMemoryAllocator::kReadWrite);
  EXPECT_FALSE(file.IsReadonly());
  EXPECT_EQ(TEST_ID, file.Id());
  EXPECT_FALSE(file.IsFull());
  EXPECT_FALSE(file.IsCorrupt());

  PersistentMemoryAllocator::Iterator iter(&file);
  uint32_t type;
  EXPECT_EQ(r123, iter.GetNext(&type));
  EXPECT_EQ(r789, iter.GetNext(&type));
  EXPECT_EQ(0U, iter.GetNext(&type));

  EXPECT_EQ(123U, file.GetType(r123));
  EXPECT_EQ(654U, file.GetType(r456));
  EXPECT_EQ(789U, file.GetType(r789));

  PersistentMemoryAllocator::MemoryInfo meminfo2;
  file.GetMemoryInfo(&meminfo2);
  EXPECT_GE(meminfo1.total, meminfo2.total);
  EXPECT_GE(meminfo1.free, meminfo2.free);
  EXPECT_EQ(mmlength, meminfo2.total);
  EXPECT_EQ(0U, meminfo2.free);

  // There's no way of knowing if Flush actually does anything but at least
  // verify that it runs without CHECK violations.
  file.Flush(false);
  file.Flush(true);

#if BUILDFLAG(IS_WIN)
  {
    test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kFlushFileBuffersOnSyncFlush);
    file.Flush(true);
  }
#endif
}

TEST(FilePersistentMemoryAllocatorTest, ExtendTest) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("extend_test");
  MemoryMappedFile::Region region = {0, 16 << 10};  // 16KiB maximum size.

  // Start with a small but valid file of persistent data.
  ASSERT_FALSE(PathExists(file_path));
  {
    LocalPersistentMemoryAllocator local(TEST_MEMORY_SIZE, TEST_ID, "");
    local.Allocate(1, 1);
    local.Allocate(11, 11);

    File writer(file_path, File::FLAG_CREATE | File::FLAG_WRITE);
    ASSERT_TRUE(writer.IsValid());
    ASSERT_TRUE(writer.Write(0, local.bytes().first(local.used())).has_value());
  }
  ASSERT_TRUE(PathExists(file_path));
  std::optional<int64_t> before_size = GetFileSize(file_path);
  ASSERT_TRUE(before_size.has_value());

  // Map it as an extendable read/write file and append to it.
  {
    auto mmfile = std::make_unique<MemoryMappedFile>();
    ASSERT_TRUE(mmfile->Initialize(
        File(file_path, File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE),
        region, MemoryMappedFile::READ_WRITE_EXTEND));
    FilePersistentMemoryAllocator allocator(
        std::move(mmfile), region.size, 0, "",
        FilePersistentMemoryAllocator::kReadWrite);
    EXPECT_EQ(static_cast<size_t>(before_size.value()), allocator.used());

    allocator.Allocate(111, 111);
    EXPECT_LT(static_cast<size_t>(before_size.value()), allocator.used());
  }

  // Validate that append worked.
  std::optional<int64_t> after_size = GetFileSize(file_path);
  ASSERT_TRUE(after_size.has_value());
  EXPECT_LT(before_size.value(), after_size.value());

  // Verify that it's still an acceptable file.
  {
    auto mmfile = std::make_unique<MemoryMappedFile>();
    ASSERT_TRUE(mmfile->Initialize(
        File(file_path, File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE),
        region, MemoryMappedFile::READ_WRITE_EXTEND));
    EXPECT_TRUE(FilePersistentMemoryAllocator::IsFileAcceptable(*mmfile, true));
    EXPECT_TRUE(
        FilePersistentMemoryAllocator::IsFileAcceptable(*mmfile, false));
  }
}

TEST(FilePersistentMemoryAllocatorTest, AcceptableTest) {
  const uint32_t kAllocAlignment =
      PersistentMemoryAllocatorTest::GetAllocAlignment();
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  LocalPersistentMemoryAllocator local(TEST_MEMORY_SIZE, TEST_ID, "");
  local.MakeIterable(local.Allocate(1, 1));
  local.MakeIterable(local.Allocate(11, 11));
  const size_t minsize = local.used();
  auto garbage = HeapArray<uint8_t>::Uninit(minsize);
  RandBytes(garbage);

  std::unique_ptr<MemoryMappedFile> mmfile;
  char filename[100];
  for (size_t filesize = minsize; filesize > 0; --filesize) {
    strings::SafeSPrintf(filename, "memory_%d_A", filesize);
    FilePath file_path = temp_dir.GetPath().AppendASCII(filename);
    ASSERT_FALSE(PathExists(file_path));
    {
      File writer(file_path, File::FLAG_CREATE | File::FLAG_WRITE);
      ASSERT_TRUE(writer.IsValid());
      ASSERT_TRUE(writer.Write(0, local.bytes().first(filesize)).has_value());
    }
    ASSERT_TRUE(PathExists(file_path));

    // Request read/write access for some sizes that are a multple of the
    // allocator's alignment size. The allocator is strict about file size
    // being a multiple of its internal alignment when doing read/write access.
    const bool read_only = (filesize % (2 * kAllocAlignment)) != 0;
    const uint32_t file_flags =
        File::FLAG_OPEN | File::FLAG_READ | (read_only ? 0 : File::FLAG_WRITE);
    const MemoryMappedFile::Access map_access =
        read_only ? MemoryMappedFile::READ_ONLY : MemoryMappedFile::READ_WRITE;

    mmfile = std::make_unique<MemoryMappedFile>();
    ASSERT_TRUE(mmfile->Initialize(File(file_path, file_flags), map_access));
    EXPECT_EQ(filesize, mmfile->bytes().size());
    if (FilePersistentMemoryAllocator::IsFileAcceptable(*mmfile, read_only)) {
      // Make sure construction doesn't crash. It will, however, cause
      // error messages warning about about a corrupted memory segment.
      FilePersistentMemoryAllocator allocator(
          std::move(mmfile), 0, 0, "",
          read_only ? FilePersistentMemoryAllocator::kReadOnly
                    : FilePersistentMemoryAllocator::kReadWrite);
      // Also make sure that iteration doesn't crash.
      PersistentMemoryAllocator::Iterator iter(&allocator);
      uint32_t type_id;
      Reference ref;
      while ((ref = iter.GetNext(&type_id)) != 0) {
        size_t size = 0;
        const char* data = allocator.GetAsArray<char>(
            ref, 0, PersistentMemoryAllocator::kSizeAny, &size);
        uint32_t type = allocator.GetType(ref);
        // Ensure compiler can't optimize-out above variables.
        (void)data;
        (void)type;
        (void)size;
      }

      // Ensure that short files are detected as corrupt and full files are not.
      EXPECT_EQ(filesize != minsize, allocator.IsCorrupt());
    } else {
      // For filesize >= minsize, the file must be acceptable. This
      // else clause (file-not-acceptable) should be reached only if
      // filesize < minsize.
      EXPECT_LT(filesize, minsize);
    }

    strings::SafeSPrintf(filename, "memory_%d_B", filesize);
    file_path = temp_dir.GetPath().AppendASCII(filename);
    ASSERT_FALSE(PathExists(file_path));
    {
      File writer(file_path, File::FLAG_CREATE | File::FLAG_WRITE);
      ASSERT_TRUE(writer.IsValid());
      writer.Write(0, garbage.first(filesize));
    }
    ASSERT_TRUE(PathExists(file_path));

    mmfile = std::make_unique<MemoryMappedFile>();
    ASSERT_TRUE(mmfile->Initialize(File(file_path, file_flags), map_access));
    EXPECT_EQ(filesize, mmfile->length());
    if (FilePersistentMemoryAllocator::IsFileAcceptable(*mmfile, read_only)) {
      // Make sure construction doesn't crash. It will, however, cause
      // error messages warning about about a corrupted memory segment.
      FilePersistentMemoryAllocator allocator(
          std::move(mmfile), 0, 0, "",
          read_only ? FilePersistentMemoryAllocator::kReadOnly
                    : FilePersistentMemoryAllocator::kReadWrite);
      EXPECT_TRUE(allocator.IsCorrupt());  // Garbage data so it should be.
    } else {
      // For filesize >= minsize, the file must be acceptable. This
      // else clause (file-not-acceptable) should be reached only if
      // filesize < minsize.
      EXPECT_GT(minsize, filesize);
    }
  }
}

TEST_F(PersistentMemoryAllocatorTest, TruncateTest) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("truncate_test");

  // Start with a small but valid file of persistent data. Keep the "used"
  // amount for both allocations.
  Reference a1_ref;
  Reference a2_ref;
  size_t a1_used;
  size_t a2_used;
  ASSERT_FALSE(PathExists(file_path));
  {
    LocalPersistentMemoryAllocator allocator(TEST_MEMORY_SIZE, TEST_ID, "");
    a1_ref = allocator.Allocate(100 << 10, 1);
    allocator.MakeIterable(a1_ref);
    a1_used = allocator.used();
    a2_ref = allocator.Allocate(200 << 10, 11);
    allocator.MakeIterable(a2_ref);
    a2_used = allocator.used();

    File writer(file_path, File::FLAG_CREATE | File::FLAG_WRITE);
    ASSERT_TRUE(writer.IsValid());
    ASSERT_TRUE(writer.Write(0, allocator.bytes()).has_value());
  }
  ASSERT_TRUE(PathExists(file_path));
  EXPECT_LE(a1_used, a2_ref);

  // Truncate the file to include everything and make sure it can be read, both
  // with read-write and read-only access.
  for (size_t file_length : {a2_used, a1_used, a1_used / 2}) {
    SCOPED_TRACE(StringPrintf("file_length=%zu", file_length));
    SetFileLength(file_path, file_length);

    for (bool read_only : {false, true}) {
      SCOPED_TRACE(StringPrintf("read_only=%s", read_only ? "true" : "false"));

      auto mmfile = std::make_unique<MemoryMappedFile>();
      ASSERT_TRUE(mmfile->Initialize(
          File(file_path, File::FLAG_OPEN |
                              (read_only ? File::FLAG_READ
                                         : File::FLAG_READ | File::FLAG_WRITE)),
          read_only ? MemoryMappedFile::READ_ONLY
                    : MemoryMappedFile::READ_WRITE));
      ASSERT_TRUE(
          FilePersistentMemoryAllocator::IsFileAcceptable(*mmfile, read_only));

      FilePersistentMemoryAllocator allocator(
          std::move(mmfile), 0, 0, "",
          read_only ? FilePersistentMemoryAllocator::kReadOnly
                    : FilePersistentMemoryAllocator::kReadWrite);

      PersistentMemoryAllocator::Iterator iter(&allocator);
      uint32_t type_id;
      EXPECT_EQ(file_length >= a1_used ? a1_ref : 0U, iter.GetNext(&type_id));
      EXPECT_EQ(file_length >= a2_used ? a2_ref : 0U, iter.GetNext(&type_id));
      EXPECT_EQ(0U, iter.GetNext(&type_id));

      // Ensure that short files are detected as corrupt and full files are not.
      EXPECT_EQ(file_length < a2_used, allocator.IsCorrupt());
    }

    // Ensure that file length was not adjusted.
    std::optional<int64_t> actual_length = GetFileSize(file_path);
    ASSERT_TRUE(actual_length.has_value());
    EXPECT_EQ(file_length, static_cast<size_t>(actual_length.value()));
  }
}

namespace {

class RecordingFlushAllocator : public PersistentMemoryAllocator {
 public:
  struct FlushCall {
    size_t offset;
    size_t length;
    bool sync;

    bool operator==(const FlushCall&) const = default;
  };

  RecordingFlushAllocator(void* base, size_t size)
      : PersistentMemoryAllocator(base,
                                  size,
                                  /*page_size=*/0,
                                  TEST_ID,
                                  "",
                                  kReadWrite) {}

  const std::vector<FlushCall>& calls() const { return calls_; }
  void clear_calls() { calls_.clear(); }

 protected:
  // PersistentMemoryAllocator:
  void FlushPartialRange(size_t offset, size_t length, bool sync) override {
    calls_.push_back({offset, length, sync});
  }

 private:
  std::vector<FlushCall> calls_;
};

}  // namespace

TEST_F(PersistentMemoryAllocatorTest, FlushBlockValidation) {
  auto buffer = HeapArray<uint64_t>::WithSize(4096 / sizeof(uint64_t));
  RecordingFlushAllocator allocator(buffer.data(), 4096);

  // Zero, unallocated, and out-of-bounds references are no-ops.
  allocator.FlushBlock(0, true);
  allocator.FlushBlock(64, true);
  allocator.FlushBlock(allocator.size(), true);
  allocator.FlushBlock(allocator.size() + 100, false);
  EXPECT_TRUE(allocator.calls().empty());

  // Valid allocated reference forwards BlockHeader + alloc_size.
  size_t alloc_size = 0;
  const Reference ref = allocator.Allocate(128, /*type_id=*/42, &alloc_size);
  ASSERT_NE(0U, ref);
  const uint8_t* block_data = allocator.GetAsArray<uint8_t>(ref, 42, 1);
  ASSERT_NE(nullptr, block_data);
  const size_t header_size =
      static_cast<size_t>(block_data - allocator.bytes().data()) - ref;
  const size_t block_size = header_size + alloc_size;

  // Unaligned reference into an allocated block is a no-op.
  allocator.FlushBlock(ref + 1, true);
  EXPECT_TRUE(allocator.calls().empty());

  allocator.FlushBlock(ref, true);
  allocator.FlushBlock(ref, false);
  EXPECT_THAT(allocator.calls(),
              testing::ElementsAre(
                  RecordingFlushAllocator::FlushCall{ref, block_size, true},
                  RecordingFlushAllocator::FlushCall{ref, block_size, false}));

  // Flush() forwards [0, used()).
  allocator.clear_calls();
  allocator.Flush(true);
  EXPECT_THAT(allocator.calls(),
              testing::ElementsAre(RecordingFlushAllocator::FlushCall{
                  0, allocator.used(), true}));
}

TEST(FilePersistentMemoryAllocatorTest, FlushBlockTest) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath file_path = temp_dir.GetPath().AppendASCII("flush_block_test");
  constexpr size_t kFileSize = 64 << 10;  // 64 KiB
  MemoryMappedFile::Region region = {0, kFileSize};

  Reference small_ref = 0;
  {
    auto mmfile = std::make_unique<MemoryMappedFile>();
    ASSERT_TRUE(mmfile->Initialize(
        File(file_path, File::FLAG_CREATE | File::FLAG_READ | File::FLAG_WRITE),
        region, MemoryMappedFile::READ_WRITE_EXTEND));
    FilePersistentMemoryAllocator allocator(
        std::move(mmfile), kFileSize, TEST_ID, "",
        FilePersistentMemoryAllocator::kReadWrite);

    // Exercise small, page-straddling (4 KiB and 16 KiB), and invalid refs to
    // verify page alignment for msync() / FlushViewOfFile() without errors.
    small_ref = allocator.Allocate(64, /*type_id=*/1);
    const Reference cross_4k_ref = allocator.Allocate(4096, /*type_id=*/2);
    const Reference filler_ref = allocator.Allocate(12000, /*type_id=*/3);
    const Reference cross_16k_ref = allocator.Allocate(4096, /*type_id=*/4);
    ASSERT_NE(0U, small_ref);
    ASSERT_NE(0U, cross_4k_ref);
    ASSERT_NE(0U, filler_ref);
    ASSERT_NE(0U, cross_16k_ref);

    allocator.FlushBlock(small_ref, false);
    allocator.FlushBlock(small_ref, true);
    allocator.FlushBlock(cross_4k_ref, true);
    allocator.FlushBlock(cross_16k_ref, false);
    allocator.FlushBlock(cross_16k_ref, true);
    allocator.FlushBlock(0, true);
    allocator.FlushBlock(kFileSize, true);
  }

  // Verify read-only allocator treats FlushBlock as a safe no-op.
  {
    auto mmfile = std::make_unique<MemoryMappedFile>();
    ASSERT_TRUE(
        mmfile->Initialize(File(file_path, File::FLAG_OPEN | File::FLAG_READ),
                           MemoryMappedFile::READ_ONLY));
    FilePersistentMemoryAllocator readonly_allocator(
        std::move(mmfile), 0, 0, "", FilePersistentMemoryAllocator::kReadOnly);
    readonly_allocator.FlushBlock(small_ref, true);
  }
}

}  // namespace base
