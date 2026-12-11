// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/persistent_sample_map.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <atomic>
#include <memory>
#include <type_traits>
#include <utility>

#include "base/bit_cast.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/persistent_histogram_allocator.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/gtest_util.h"
#include "base/threading/platform_thread.h"
#include "base/threading/simple_thread.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {
namespace {

// Matches the persistent layout of `SampleRecord` in persistent_sample_map.cc.
struct RawSampleRecord {
  static constexpr uint32_t kPersistentTypeId = 0x8FE6A69F + 1;
  static constexpr size_t kExpectedInstanceSize = 16;

  uint64_t id;
  HistogramBase::Sample32 value;
  std::atomic<HistogramBase::Count32> count;
};
static_assert(sizeof(RawSampleRecord) == 16);

template <typename T>
  requires(std::is_integral_v<T>)
void AtomicStoreRelaxed(T& field, T value) {
  if constexpr (sizeof(T) <= sizeof(void*)) {
    std::atomic_ref<T>(field).store(value, std::memory_order_relaxed);
  } else {
    auto bytes = base::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
    auto field_bytes = base::byte_span_from_ref(field);
    for (size_t i = 0; i < bytes.size(); ++i) {
      std::atomic_ref<uint8_t>(field_bytes[i])
          .store(bytes[i], std::memory_order_relaxed);
    }
  }
}

template <typename Fn>
class LambdaDelegate : public DelegateSimpleThread::Delegate {
 public:
  explicit LambdaDelegate(Fn fn) : fn_(std::move(fn)) {}
  void Run() override { fn_(); }

 private:
  Fn fn_;
};

std::unique_ptr<PersistentHistogramAllocator> CreateHistogramAllocator(
    size_t bytes) {
  return std::make_unique<PersistentHistogramAllocator>(
      std::make_unique<LocalPersistentMemoryAllocator>(bytes, 0, ""));
}

std::unique_ptr<PersistentHistogramAllocator> DuplicateHistogramAllocator(
    PersistentHistogramAllocator* original) {
  return std::make_unique<PersistentHistogramAllocator>(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(original->data()), original->length(), 0,
          original->Id(), original->Name(),
          PersistentMemoryAllocator::kReadWrite));
}

TEST(PersistentSampleMapTest, AccumulateTest) {
  std::unique_ptr<PersistentHistogramAllocator> allocator =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta;
  PersistentSampleMap samples(1, allocator.get(), &meta);

  samples.Accumulate(1, 100);
  samples.Accumulate(2, 200);
  samples.Accumulate(1, -200);
  EXPECT_EQ(-100, samples.GetCount(1));
  EXPECT_EQ(200, samples.GetCount(2));

  EXPECT_EQ(300, samples.sum());
  EXPECT_EQ(100, samples.TotalCount());
  EXPECT_EQ(samples.redundant_count(), samples.TotalCount());
}

TEST(PersistentSampleMapTest, Accumulate_LargeValuesDontOverflow) {
  std::unique_ptr<PersistentHistogramAllocator> allocator =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta;
  PersistentSampleMap samples(1, allocator.get(), &meta);

  samples.Accumulate(250000000, 100);
  samples.Accumulate(500000000, 200);
  samples.Accumulate(250000000, -200);
  EXPECT_EQ(-100, samples.GetCount(250000000));
  EXPECT_EQ(200, samples.GetCount(500000000));

  EXPECT_EQ(75000000000LL, samples.sum());
  EXPECT_EQ(100, samples.TotalCount());
  EXPECT_EQ(samples.redundant_count(), samples.TotalCount());
}

TEST(PersistentSampleMapTest, AddSubtractTest) {
  std::unique_ptr<PersistentHistogramAllocator> allocator1 =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta1;
  PersistentSampleMap samples1(1, allocator1.get(), &meta1);
  samples1.Accumulate(1, 100);
  samples1.Accumulate(2, 100);
  samples1.Accumulate(3, 100);

  std::unique_ptr<PersistentHistogramAllocator> allocator2 =
      DuplicateHistogramAllocator(allocator1.get());
  HistogramSamples::Metadata meta2;
  PersistentSampleMap samples2(2, allocator2.get(), &meta2);
  samples2.Accumulate(1, 200);
  samples2.Accumulate(2, 200);
  samples2.Accumulate(4, 200);

  samples1.Add(samples2);
  EXPECT_EQ(300, samples1.GetCount(1));
  EXPECT_EQ(300, samples1.GetCount(2));
  EXPECT_EQ(100, samples1.GetCount(3));
  EXPECT_EQ(200, samples1.GetCount(4));
  EXPECT_EQ(2000, samples1.sum());
  EXPECT_EQ(900, samples1.TotalCount());
  EXPECT_EQ(samples1.redundant_count(), samples1.TotalCount());

  samples1.Subtract(samples2);
  EXPECT_EQ(100, samples1.GetCount(1));
  EXPECT_EQ(100, samples1.GetCount(2));
  EXPECT_EQ(100, samples1.GetCount(3));
  EXPECT_EQ(0, samples1.GetCount(4));
  EXPECT_EQ(600, samples1.sum());
  EXPECT_EQ(300, samples1.TotalCount());
  EXPECT_EQ(samples1.redundant_count(), samples1.TotalCount());
}

TEST(PersistentSampleMapTest, PersistenceTest) {
  std::unique_ptr<PersistentHistogramAllocator> allocator1 =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta12;
  PersistentSampleMap samples1(12, allocator1.get(), &meta12);
  samples1.Accumulate(1, 100);
  samples1.Accumulate(2, 200);
  samples1.Accumulate(1, -200);
  samples1.Accumulate(-1, 1);
  EXPECT_EQ(-100, samples1.GetCount(1));
  EXPECT_EQ(200, samples1.GetCount(2));
  EXPECT_EQ(1, samples1.GetCount(-1));
  EXPECT_EQ(299, samples1.sum());
  EXPECT_EQ(101, samples1.TotalCount());
  EXPECT_EQ(samples1.redundant_count(), samples1.TotalCount());

  std::unique_ptr<PersistentHistogramAllocator> allocator2 =
      DuplicateHistogramAllocator(allocator1.get());
  PersistentSampleMap samples2(12, allocator2.get(), &meta12);
  EXPECT_EQ(samples1.id(), samples2.id());
  EXPECT_EQ(samples1.sum(), samples2.sum());
  EXPECT_EQ(samples1.redundant_count(), samples2.redundant_count());
  EXPECT_EQ(samples1.TotalCount(), samples2.TotalCount());
  EXPECT_EQ(-100, samples2.GetCount(1));
  EXPECT_EQ(200, samples2.GetCount(2));
  EXPECT_EQ(1, samples2.GetCount(-1));
  EXPECT_EQ(299, samples2.sum());
  EXPECT_EQ(101, samples2.TotalCount());
  EXPECT_EQ(samples2.redundant_count(), samples2.TotalCount());

  samples1.Accumulate(-1, -1);
  EXPECT_EQ(0, samples2.GetCount(3));
  EXPECT_EQ(0, samples1.GetCount(3));
  samples2.Accumulate(3, 300);
  EXPECT_EQ(300, samples2.GetCount(3));
  EXPECT_EQ(300, samples1.GetCount(3));
  EXPECT_EQ(samples1.sum(), samples2.sum());
  EXPECT_EQ(samples1.redundant_count(), samples2.redundant_count());
  EXPECT_EQ(samples1.TotalCount(), samples2.TotalCount());

  EXPECT_EQ(0, samples2.GetCount(4));
  EXPECT_EQ(0, samples1.GetCount(4));
  samples1.Accumulate(4, 400);
  EXPECT_EQ(400, samples2.GetCount(4));
  EXPECT_EQ(400, samples1.GetCount(4));
  samples2.Accumulate(4, 4000);
  EXPECT_EQ(4400, samples2.GetCount(4));
  EXPECT_EQ(4400, samples1.GetCount(4));
  EXPECT_EQ(samples1.sum(), samples2.sum());
  EXPECT_EQ(samples1.redundant_count(), samples2.redundant_count());
  EXPECT_EQ(samples1.TotalCount(), samples2.TotalCount());
}

TEST(PersistentSampleMapTest, ImportSamplesUsesSnapshottedRecordValue) {
  std::unique_ptr<PersistentHistogramAllocator> allocator1 =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta12;
  PersistentSampleMap samples12(12, allocator1.get(), &meta12);
  samples12.Accumulate(10, 5);
  samples12.Accumulate(20, 7);

  HistogramSamples::Metadata meta99;
  PersistentSampleMap samples99(99, allocator1.get(), &meta99);
  samples99.Accumulate(1, 1);

  // Pre-load `id = 12`'s records into `allocator2`'s
  // `PersistentSparseHistogramDataManager` by querying `id = 99` first.
  std::unique_ptr<PersistentHistogramAllocator> allocator2 =
      DuplicateHistogramAllocator(allocator1.get());
  HistogramSamples::Metadata reader_meta99;
  PersistentSampleMap reader99(99, allocator2.get(), &reader_meta99);
  EXPECT_EQ(1, reader99.GetCount(1));

  // Mutate the first `id = 12` record's `value` (10 -> 20) and `id` (12 -> 999)
  // in shared memory after `LoadRecords()` has already snapshotted it.
  RawSampleRecord* first_record = nullptr;
  PersistentMemoryAllocator::Iterator iter(allocator1->memory_allocator());
  while (PersistentMemoryAllocator::Reference ref =
             iter.GetNextOfType<RawSampleRecord>()) {
    RawSampleRecord* rec =
        allocator1->memory_allocator()->GetAsObject<RawSampleRecord>(ref);
    if (rec && rec->id == 12 && rec->value == 10) {
      first_record = rec;
      break;
    }
  }
  ASSERT_TRUE(first_record);
  AtomicStoreRelaxed(first_record->value, HistogramBase::Sample32{20});
  AtomicStoreRelaxed(first_record->id, uint64_t{999});

  // `GetCount(20)` must use the snapshotted values ({ref1, 10}, {ref2, 20})
  // rather than re-reading `record->id` or `record->value` (which previously
  // crashed on `DCHECK_EQ(id(), record->id)` and `CHECK_EQ(refs.back(), ref)`).
  HistogramSamples::Metadata reader_meta12;
  PersistentSampleMap reader12(12, allocator2.get(), &reader_meta12);
  EXPECT_EQ(7, reader12.GetCount(20));
  EXPECT_EQ(5, reader12.GetCount(10));
  EXPECT_EQ(12, reader12.TotalCount());

  // Append a duplicate record for `(id = 12, value = 10)` with a non-zero
  // count; importing it must ignore the duplicate without DCHECK-crashing.
  RawSampleRecord* duplicate =
      allocator1->memory_allocator()->New<RawSampleRecord>();
  ASSERT_TRUE(duplicate);
  duplicate->id = 12;
  duplicate->value = 10;
  duplicate->count.store(42, std::memory_order_relaxed);
  allocator1->memory_allocator()->MakeIterable(
      allocator1->memory_allocator()->GetAsReference(duplicate));
  EXPECT_EQ(12, reader12.TotalCount());
  EXPECT_EQ(5, reader12.GetCount(10));
}

// Verify `Accumulate()` falls back to heap storage without null-dereferencing
// if `CreateNew()` returns a non-zero reference that `ImportSamples()` cannot
// subsequently find (simulated by corrupting `SharedMetadata::tailptr` before
// `MakeIterable()` links the newly created record).
TEST(PersistentSampleMapTest, AccumulateFallsBackToHeapWhenImportFails) {
  std::unique_ptr<PersistentHistogramAllocator> allocator =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  PersistentMemoryAllocator* mem = allocator->memory_allocator();
  RawSampleRecord* rec_a = mem->New<RawSampleRecord>();
  ASSERT_TRUE(rec_a);
  rec_a->id = 50;
  rec_a->value = 1;
  rec_a->count.store(1, std::memory_order_relaxed);
  const PersistentMemoryAllocator::Reference ref_a = mem->GetAsReference(rec_a);
  mem->MakeIterable(ref_a);

  RawSampleRecord* rec_b = mem->New<RawSampleRecord>();
  ASSERT_TRUE(rec_b);
  rec_b->id = 50;
  rec_b->value = 2;
  rec_b->count.store(2, std::memory_order_relaxed);
  const PersistentMemoryAllocator::Reference ref_b = mem->GetAsReference(rec_b);
  mem->MakeIterable(ref_b);

  // `SharedMetadata` occupies bytes `[0, ref_a)` and `tailptr` is the unique
  // uint32_t word in that header holding `ref_b`.
  ASSERT_EQ(0u, ref_a % sizeof(uint32_t));
  // SAFETY: `mem->data()` points to at least `ref_a` bytes of allocator
  // metadata preceding the first allocated block at `ref_a`.
  base::span<uint32_t> header_words = UNSAFE_BUFFERS(
      base::span(reinterpret_cast<uint32_t*>(const_cast<void*>(mem->data())),
                 ref_a / sizeof(uint32_t)));
  size_t tailptr_matches = 0;
  for (uint32_t& word : header_words) {
    if (word == ref_b) {
      word = 0xFFFFFFFFu;
      ++tailptr_matches;
    }
  }
  ASSERT_EQ(1u, tailptr_matches);
  ASSERT_FALSE(mem->IsCorrupt());

  HistogramSamples::Metadata meta50;
  PersistentSampleMap samples50(50, allocator.get(), &meta50);
  samples50.Accumulate(30, 9);
  EXPECT_TRUE(mem->IsCorrupt());
  EXPECT_EQ(9, samples50.GetCount(30));
}

TEST(PersistentSampleMapTest, ImportSamplesConcurrentSharedMemoryMutation) {
  std::unique_ptr<PersistentHistogramAllocator> allocator =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta12;
  PersistentSampleMap samples12(12, allocator.get(), &meta12);
  samples12.Accumulate(10, 5);
  samples12.Accumulate(20, 7);

  HistogramSamples::Metadata meta99;
  PersistentSampleMap samples99(99, allocator.get(), &meta99);
  samples99.Accumulate(1, 3);

  RawSampleRecord* rec1 = nullptr;
  RawSampleRecord* rec2 = nullptr;
  PersistentMemoryAllocator::Iterator iter(allocator->memory_allocator());
  while (PersistentMemoryAllocator::Reference ref =
             iter.GetNextOfType<RawSampleRecord>()) {
    RawSampleRecord* rec =
        allocator->memory_allocator()->GetAsObject<RawSampleRecord>(ref);
    if (rec && rec->id == 12 && rec->value == 10) {
      rec1 = rec;
    } else if (rec && rec->id == 12 && rec->value == 20) {
      rec2 = rec;
    }
  }
  ASSERT_TRUE(rec1);
  ASSERT_TRUE(rec2);

  WaitableEvent started;
  std::atomic<bool> stop{false};
  LambdaDelegate delegate([&] {
    size_t iteration = 0;
    do {
      const bool flip = (iteration & 1u) != 0;
      AtomicStoreRelaxed(rec1->id, flip ? uint64_t{99} : uint64_t{12});
      AtomicStoreRelaxed(rec1->value, flip ? HistogramBase::Sample32{20}
                                           : HistogramBase::Sample32{10});
      AtomicStoreRelaxed(rec2->id, flip ? uint64_t{12} : uint64_t{99});
      AtomicStoreRelaxed(rec2->value, flip ? HistogramBase::Sample32{10}
                                           : HistogramBase::Sample32{20});
      if (++iteration == 1) {
        started.Signal();
      } else if ((iteration & 15u) == 0) {
        PlatformThread::YieldCurrentThread();
      }
    } while (!stop.load(std::memory_order_relaxed));
    // Restore the original consistent state before joining so the post-join
    // check always observes both records under `id = 12`.
    AtomicStoreRelaxed(rec1->id, uint64_t{12});
    AtomicStoreRelaxed(rec1->value, HistogramBase::Sample32{10});
    AtomicStoreRelaxed(rec2->id, uint64_t{12});
    AtomicStoreRelaxed(rec2->value, HistogramBase::Sample32{20});
  });
  DelegateSimpleThread mutator(&delegate, "ShmSampleRecordMutator");
  mutator.Start();
  started.Wait();

  for (int i = 0; i < 200; ++i) {
    std::unique_ptr<PersistentHistogramAllocator> dup =
        DuplicateHistogramAllocator(allocator.get());
    HistogramSamples::Metadata reader_meta99;
    PersistentSampleMap reader99(99, dup.get(), &reader_meta99);
    reader99.GetCount(1);

    HistogramSamples::Metadata reader_meta12;
    PersistentSampleMap reader12(12, dup.get(), &reader_meta12);
    reader12.GetCount(20);
    reader12.GetCount(10);
    reader12.TotalCount();

    std::unique_ptr<SampleCountIterator> it = reader12.Iterator();
    while (!it->Done()) {
      HistogramBase::Sample32 min = 0;
      int64_t max = 0;
      HistogramBase::Count32 count = 0;
      it->Get(&min, &max, &count);
      EXPECT_EQ(int64_t{min} + 1, max);
      it->Next();
    }
  }

  stop.store(true, std::memory_order_relaxed);
  mutator.Join();

  std::unique_ptr<PersistentHistogramAllocator> final_dup =
      DuplicateHistogramAllocator(allocator.get());
  HistogramSamples::Metadata final_meta;
  PersistentSampleMap final_reader(12, final_dup.get(), &final_meta);
  EXPECT_EQ(5, final_reader.GetCount(10));
  EXPECT_EQ(7, final_reader.GetCount(20));
  EXPECT_EQ(12, final_reader.TotalCount());
}

TEST(PersistentSampleMapIteratorTest, IterateTest) {
  std::unique_ptr<PersistentHistogramAllocator> allocator =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta;
  PersistentSampleMap samples(1, allocator.get(), &meta);
  samples.Accumulate(1, 100);
  samples.Accumulate(2, 200);
  samples.Accumulate(4, -300);
  samples.Accumulate(5, 0);

  std::unique_ptr<SampleCountIterator> it = samples.Iterator();

  HistogramBase::Sample32 min;
  int64_t max;
  HistogramBase::Count32 count;

  it->Get(&min, &max, &count);
  EXPECT_EQ(1, min);
  EXPECT_EQ(2, max);
  EXPECT_EQ(100, count);
  EXPECT_FALSE(it->GetBucketIndex(nullptr));

  it->Next();
  it->Get(&min, &max, &count);
  EXPECT_EQ(2, min);
  EXPECT_EQ(3, max);
  EXPECT_EQ(200, count);

  it->Next();
  it->Get(&min, &max, &count);
  EXPECT_EQ(4, min);
  EXPECT_EQ(5, max);
  EXPECT_EQ(-300, count);

  it->Next();
  EXPECT_TRUE(it->Done());
}

TEST(PersistentSampleMapIteratorTest, SkipEmptyRanges) {
  std::unique_ptr<PersistentHistogramAllocator> allocator1 =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta1;
  PersistentSampleMap samples1(1, allocator1.get(), &meta1);
  samples1.Accumulate(5, 1);
  samples1.Accumulate(10, 2);
  samples1.Accumulate(15, 3);
  samples1.Accumulate(20, 4);
  samples1.Accumulate(25, 5);

  std::unique_ptr<PersistentHistogramAllocator> allocator2 =
      DuplicateHistogramAllocator(allocator1.get());
  HistogramSamples::Metadata meta2;
  PersistentSampleMap samples2(2, allocator2.get(), &meta2);
  samples2.Accumulate(5, 1);
  samples2.Accumulate(20, 4);
  samples2.Accumulate(25, 5);

  samples1.Subtract(samples2);

  std::unique_ptr<SampleCountIterator> it = samples1.Iterator();
  EXPECT_FALSE(it->Done());

  HistogramBase::Sample32 min;
  int64_t max;
  HistogramBase::Count32 count;

  it->Get(&min, &max, &count);
  EXPECT_EQ(10, min);
  EXPECT_EQ(11, max);
  EXPECT_EQ(2, count);

  it->Next();
  EXPECT_FALSE(it->Done());

  it->Get(&min, &max, &count);
  EXPECT_EQ(15, min);
  EXPECT_EQ(16, max);
  EXPECT_EQ(3, count);

  it->Next();
  EXPECT_TRUE(it->Done());
}

TEST(PersistentSampleMapIteratorDeathTest, IterateDoneTest) {
  std::unique_ptr<PersistentHistogramAllocator> allocator =
      CreateHistogramAllocator(64 << 10);  // 64 KiB
  HistogramSamples::Metadata meta;
  PersistentSampleMap samples(1, allocator.get(), &meta);

  std::unique_ptr<SampleCountIterator> it = samples.Iterator();

  EXPECT_TRUE(it->Done());

  HistogramBase::Sample32 min;
  int64_t max;
  HistogramBase::Count32 count;
  EXPECT_DCHECK_DEATH(it->Get(&min, &max, &count));

  EXPECT_DCHECK_DEATH(it->Next());

  samples.Accumulate(1, 100);
  it = samples.Iterator();
  EXPECT_FALSE(it->Done());
}

}  // namespace
}  // namespace base
