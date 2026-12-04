// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/persistent_histogram_allocator.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/atomicops.h"
#include "base/bit_cast.h"
#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/debug/leak_annotations.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/memory_mapped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/bucket_ranges.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/metrics/ranges_manager.h"
#include "base/metrics/sample_vector.h"
#include "base/metrics/sparse_histogram.h"
#include "base/metrics/statistics_recorder.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/platform_thread.h"
#include "base/threading/simple_thread.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

class PersistentHistogramAllocatorTest : public testing::Test {
 public:
  PersistentHistogramAllocatorTest(const PersistentHistogramAllocatorTest&) =
      delete;
  PersistentHistogramAllocatorTest& operator=(
      const PersistentHistogramAllocatorTest&) = delete;

 protected:
  constexpr static int32_t kAllocatorMemorySize = 64 << 10;  // 64 KiB

  PersistentHistogramAllocatorTest()
      : statistics_recorder_(StatisticsRecorder::CreateTemporaryForTesting()) {
    CreatePersistentHistogramAllocator();

    // Reset the static histogram pointer that PersistentSampleVector uses to
    // track the result of MountExistingCountsStorage, in case a previous test
    // has caused it to already be initialized. This ensures a known state for
    // the current test.
    PersistentSampleVector::ResetMountExistingCountsStorageResultForTesting();
  }
  ~PersistentHistogramAllocatorTest() override {
    DestroyPersistentHistogramAllocator();
  }

  void CreatePersistentHistogramAllocator() {
    // GlobalHistogramAllocator is never deleted, hence intentionally leak
    // allocated memory in this test.
    allocator_memory_ = new char[kAllocatorMemorySize]();
    ANNOTATE_LEAKING_OBJECT_PTR(allocator_memory_);

    GlobalHistogramAllocator::ReleaseForTesting();
    GlobalHistogramAllocator::CreateWithPersistentMemory(
        allocator_memory_, kAllocatorMemorySize, 0, 0,
        "PersistentHistogramAllocatorTest");
    allocator_ = GlobalHistogramAllocator::Get()->memory_allocator();
  }

  void DestroyPersistentHistogramAllocator() {
    allocator_ = nullptr;
    GlobalHistogramAllocator::ReleaseForTesting();
  }

  static std::unique_ptr<PersistentHistogramAllocator>
  WrapAllocatorMemoryReadWrite(const PersistentMemoryAllocator* source,
                               bool use_local_ranges_manager = false) {
    auto recovery = std::make_unique<PersistentHistogramAllocator>(
        std::make_unique<PersistentMemoryAllocator>(
            const_cast<void*>(source->data()), source->size(), 0, 0, "",
            PersistentMemoryAllocator::kReadWrite));
    if (use_local_ranges_manager) {
      recovery->SetRangesManager(new RangesManager());
    }
    return recovery;
  }

  std::unique_ptr<PersistentHistogramAllocator> CreateChildRecoveryAllocator(
      FunctionRef<void()> populate_child,
      bool use_local_ranges_manager = false) {
    std::unique_ptr<StatisticsRecorder> local_sr =
        StatisticsRecorder::CreateTemporaryForTesting();
    GlobalHistogramAllocator* old_allocator =
        GlobalHistogramAllocator::ReleaseForTesting();
    GlobalHistogramAllocator::CreateWithLocalMemory(kAllocatorMemorySize, 0,
                                                    "");
    EXPECT_TRUE(GlobalHistogramAllocator::Get());
    populate_child();
    GlobalHistogramAllocator* child_allocator =
        GlobalHistogramAllocator::ReleaseForTesting();
    local_sr.reset();
    GlobalHistogramAllocator::Set(old_allocator);
    return WrapAllocatorMemoryReadWrite(child_allocator->memory_allocator(),
                                        use_local_ranges_manager);
  }

  std::unique_ptr<StatisticsRecorder> statistics_recorder_;
  raw_ptr<char> allocator_memory_ = nullptr;
  raw_ptr<PersistentMemoryAllocator> allocator_ = nullptr;
};

TEST_F(PersistentHistogramAllocatorTest, CreateAndIterate) {
  PersistentMemoryAllocator::MemoryInfo meminfo0;
  allocator_->GetMemoryInfo(&meminfo0);

  // Try basic construction
  HistogramBase* histogram = Histogram::FactoryGet(
      "TestHistogram", 1, 1000, 10, HistogramBase::kUmaTargetedHistogramFlag);
  EXPECT_TRUE(histogram);
  histogram->CheckName("TestHistogram");
  PersistentMemoryAllocator::MemoryInfo meminfo1;
  allocator_->GetMemoryInfo(&meminfo1);
  EXPECT_GT(meminfo0.free, meminfo1.free);

  HistogramBase* linear_histogram =
      LinearHistogram::FactoryGet("TestLinearHistogram", 1, 1000, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
  EXPECT_TRUE(linear_histogram);
  linear_histogram->CheckName("TestLinearHistogram");
  PersistentMemoryAllocator::MemoryInfo meminfo2;
  allocator_->GetMemoryInfo(&meminfo2);
  EXPECT_GT(meminfo1.free, meminfo2.free);

  HistogramBase* boolean_histogram = BooleanHistogram::FactoryGet(
      "TestBooleanHistogram", HistogramBase::kUmaTargetedHistogramFlag);
  EXPECT_TRUE(boolean_histogram);
  boolean_histogram->CheckName("TestBooleanHistogram");
  PersistentMemoryAllocator::MemoryInfo meminfo3;
  allocator_->GetMemoryInfo(&meminfo3);
  EXPECT_GT(meminfo2.free, meminfo3.free);

  std::vector<int> custom_ranges;
  custom_ranges.push_back(1);
  custom_ranges.push_back(5);
  HistogramBase* custom_histogram =
      CustomHistogram::FactoryGet("TestCustomHistogram", custom_ranges,
                                  HistogramBase::kUmaTargetedHistogramFlag);
  EXPECT_TRUE(custom_histogram);
  custom_histogram->CheckName("TestCustomHistogram");
  PersistentMemoryAllocator::MemoryInfo meminfo4;
  allocator_->GetMemoryInfo(&meminfo4);
  EXPECT_GT(meminfo3.free, meminfo4.free);

  PersistentMemoryAllocator::Iterator iter(allocator_);
  uint32_t type;
  EXPECT_NE(0U, iter.GetNext(&type));  // Histogram
  EXPECT_NE(0U, iter.GetNext(&type));  // LinearHistogram
  EXPECT_NE(0U, iter.GetNext(&type));  // BooleanHistogram
  EXPECT_NE(0U, iter.GetNext(&type));  // CustomHistogram
  EXPECT_EQ(0U, iter.GetNext(&type));

  // Create a second allocator and have it access the memory of the first.
  std::unique_ptr<HistogramBase> recovered;
  PersistentHistogramAllocator recovery(
      std::make_unique<PersistentMemoryAllocator>(
          allocator_memory_, kAllocatorMemorySize, 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator histogram_iter(&recovery);

  recovered = histogram_iter.GetNext();
  ASSERT_TRUE(recovered);
  recovered->CheckName("TestHistogram");

  recovered = histogram_iter.GetNext();
  ASSERT_TRUE(recovered);
  recovered->CheckName("TestLinearHistogram");

  recovered = histogram_iter.GetNext();
  ASSERT_TRUE(recovered);
  recovered->CheckName("TestBooleanHistogram");

  recovered = histogram_iter.GetNext();
  ASSERT_TRUE(recovered);
  recovered->CheckName("TestCustomHistogram");

  recovered = histogram_iter.GetNext();
  EXPECT_FALSE(recovered);
}

TEST_F(PersistentHistogramAllocatorTest, LocalHistogramsAreNotPersistent) {
  PersistentMemoryAllocator::MemoryInfo meminfo0;
  allocator_->GetMemoryInfo(&meminfo0);

  HistogramBase* histogram = Histogram::FactoryGet("LocalHistogram", 1, 1000,
                                                   10, HistogramBase::kNoFlags);
  ASSERT_TRUE(histogram);
  EXPECT_FALSE(histogram->HasFlags(HistogramBase::kIsPersistent));

  HistogramBase* linear_histogram = LinearHistogram::FactoryGet(
      "LocalLinearHistogram", 1, 1000, 10, HistogramBase::kNoFlags);
  ASSERT_TRUE(linear_histogram);
  EXPECT_FALSE(linear_histogram->HasFlags(HistogramBase::kIsPersistent));

  HistogramBase* boolean_histogram = BooleanHistogram::FactoryGet(
      "LocalBooleanHistogram", HistogramBase::kNoFlags);
  ASSERT_TRUE(boolean_histogram);
  EXPECT_FALSE(boolean_histogram->HasFlags(HistogramBase::kIsPersistent));

  HistogramBase* custom_histogram = CustomHistogram::FactoryGet(
      "LocalCustomHistogram", {1, 5}, HistogramBase::kNoFlags);
  ASSERT_TRUE(custom_histogram);
  EXPECT_FALSE(custom_histogram->HasFlags(HistogramBase::kIsPersistent));

  HistogramBase* sparse_histogram = SparseHistogram::FactoryGet(
      "LocalSparseHistogram", HistogramBase::kNoFlags);
  ASSERT_TRUE(sparse_histogram);
  EXPECT_FALSE(sparse_histogram->HasFlags(HistogramBase::kIsPersistent));

  PersistentMemoryAllocator::MemoryInfo meminfo1;
  allocator_->GetMemoryInfo(&meminfo1);
  EXPECT_EQ(meminfo0.free, meminfo1.free);

  PersistentHistogramAllocator::Iterator histogram_iter(
      GlobalHistogramAllocator::Get());
  EXPECT_FALSE(histogram_iter.GetNext());
}

// Tests that persistent histograms can be recovered from a file mapped strictly
// as OS READ_ONLY memory, similar to what `FileMetricsProvider` does on
// startup.
TEST_F(PersistentHistogramAllocatorTest, FileReadonlyRecovery) {
  constexpr char kHistogramName[] = "ReadOnlyTestHistogram";
  constexpr char kLinearHistogramName[] = "ReadOnlyTestLinearHistogram";
  constexpr char kBooleanHistogramName[] = "ReadOnlyTestBooleanHistogram";
  constexpr char kCustomHistogramName[] = "ReadOnlyTestCustomHistogram";
  constexpr char kSparseHistogramName[] = "ReadOnlyTestSparseHistogram";

  // 1. Create a persistent standard histogram testing all flags.
  HistogramBase* histogram = Histogram::FactoryGet(kHistogramName, 1, 1000, 10,
                                                   HistogramBase::kAllFlags);
  ASSERT_TRUE(histogram);
  histogram->Add(50);

  // 2. Create a persistent linear histogram testing all flags.
  HistogramBase* linear_histogram = LinearHistogram::FactoryGet(
      kLinearHistogramName, 1, 1000, 10, HistogramBase::kAllFlags);
  ASSERT_TRUE(linear_histogram);
  linear_histogram->Add(50);

  // 3. Create a persistent boolean histogram testing all flags.
  HistogramBase* boolean_histogram = BooleanHistogram::FactoryGet(
      kBooleanHistogramName, HistogramBase::kAllFlags);
  ASSERT_TRUE(boolean_histogram);
  boolean_histogram->Add(1);

  // 4. Create a persistent custom histogram testing all flags.
  const std::vector<int> custom_ranges = {1, 5, 10, 50, 100};
  HistogramBase* custom_histogram = CustomHistogram::FactoryGet(
      kCustomHistogramName, custom_ranges, HistogramBase::kAllFlags);
  ASSERT_TRUE(custom_histogram);
  custom_histogram->Add(5);

  // 5. Create a persistent sparse histogram testing all flags.
  HistogramBase* sparse_histogram = SparseHistogram::FactoryGet(
      kSparseHistogramName, HistogramBase::kAllFlags);
  ASSERT_TRUE(sparse_histogram);
  sparse_histogram->Add(50);

  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const FilePath file_path =
      temp_dir.GetPath().AppendASCII("persistent_memory.pma");

  // Write allocator memory to a temporary file.
  ASSERT_TRUE(WriteFile(file_path, std::string_view(allocator_memory_.get(),
                                                    kAllocatorMemorySize)));

  // Map the file strictly as READ_ONLY.
  auto mmfile = std::make_unique<MemoryMappedFile>();
  ASSERT_TRUE(
      mmfile->Initialize(File(file_path, File::FLAG_OPEN | File::FLAG_READ),
                         MemoryMappedFile::READ_ONLY));
  EXPECT_TRUE(mmfile->IsValid());

  auto readonly_file_allocator =
      std::make_unique<FilePersistentMemoryAllocator>(
          std::move(mmfile), 0, 0, "", PersistentMemoryAllocator::kReadOnly);
  EXPECT_TRUE(readonly_file_allocator->IsReadonly());

  PersistentHistogramAllocator recovery_readonly(
      std::move(readonly_file_allocator));
  PersistentHistogramAllocator::Iterator it(&recovery_readonly);

  const char* const kExpectedNames[] = {
      kHistogramName, kLinearHistogramName, kBooleanHistogramName,
      kCustomHistogramName, kSparseHistogramName};

  // Verify recovery of all histograms from read-only PMA. Process-local flags
  // (`kCallbackExists` and `kIPCSerializationSourceFlag`) are masked out on
  // recovery while all valid persistent flags are preserved.
  constexpr int32_t kExpectedRecoveredFlags =
      HistogramBase::kAllFlags & ~(HistogramBase::kCallbackExists |
                                   HistogramBase::kIPCSerializationSourceFlag);
  std::unique_ptr<base::HistogramBase> recovered;
  for (const char* expected_name : kExpectedNames) {
    recovered = it.GetNext();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(expected_name, recovered->histogram_name());
    EXPECT_EQ(kExpectedRecoveredFlags, recovered->flags());
    EXPECT_EQ(1, recovered->SnapshotSamples()->TotalCount());
  }

  EXPECT_FALSE(it.GetNext());

#if !defined(THREAD_SANITIZER)
  // Verify that attempting to write/add a sample to a read-only histogram
  // is intercepted by OS page protection and crashes the process with SIGSEGV.
  // Death tests are notoriously slow/flaky under TSan.
  EXPECT_DEATH_IF_SUPPORTED(recovered->Add(100), "");
#endif
}

TEST_F(PersistentHistogramAllocatorTest, ConstructPaths) {
  const FilePath dir_path(FILE_PATH_LITERAL("foo/"));
  const std::string dir_string =
      dir_path.NormalizePathSeparators().AsUTF8Unsafe();

  FilePath path = GlobalHistogramAllocator::ConstructFilePath(dir_path, "bar");
  EXPECT_EQ(dir_string + "bar.pma", path.AsUTF8Unsafe());

  std::string name;
  Time stamp;
  ProcessId pid;
  EXPECT_FALSE(
      GlobalHistogramAllocator::ParseFilePath(path, &name, nullptr, nullptr));
  EXPECT_FALSE(
      GlobalHistogramAllocator::ParseFilePath(path, nullptr, &stamp, nullptr));
  EXPECT_FALSE(
      GlobalHistogramAllocator::ParseFilePath(path, nullptr, nullptr, &pid));

  path = GlobalHistogramAllocator::ConstructFilePathForUploadDir(
      dir_path, "bar", Time::FromTimeT(12345), 6789);
  EXPECT_EQ(dir_string + "bar-3039-1A85.pma", path.AsUTF8Unsafe());
  ASSERT_TRUE(
      GlobalHistogramAllocator::ParseFilePath(path, &name, &stamp, &pid));
  EXPECT_EQ(name, "bar");
  EXPECT_EQ(Time::FromTimeT(12345), stamp);
  EXPECT_EQ(static_cast<ProcessId>(6789), pid);
}

TEST_F(PersistentHistogramAllocatorTest, CreateWithFile) {
  const char temp_name[] = "CreateWithFileTest";
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath temp_file = temp_dir.GetPath().AppendASCII(temp_name);
  const size_t temp_size = 64 << 10;  // 64 KiB

  // Test creation of a new file.
  DestroyPersistentHistogramAllocator();
  GlobalHistogramAllocator::CreateWithFile(temp_file, temp_size, 0, temp_name);
  EXPECT_EQ(std::string(temp_name),
            GlobalHistogramAllocator::Get()->memory_allocator()->Name());

  // Test re-open of a possibly-existing file.
  DestroyPersistentHistogramAllocator();
  GlobalHistogramAllocator::CreateWithFile(temp_file, temp_size, 0, "");
  EXPECT_EQ(std::string(temp_name),
            GlobalHistogramAllocator::Get()->memory_allocator()->Name());

  // Test re-open of an known-existing file.
  DestroyPersistentHistogramAllocator();
  GlobalHistogramAllocator::CreateWithFile(temp_file, 0, 0, "");
  EXPECT_EQ(std::string(temp_name),
            GlobalHistogramAllocator::Get()->memory_allocator()->Name());

  // Final release so file and temp-dir can be removed.
  DestroyPersistentHistogramAllocator();
}

TEST_F(PersistentHistogramAllocatorTest, CreateSpareFile) {
  const char temp_name[] = "CreateSpareFileTest.pma";
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath temp_file = temp_dir.GetPath().AppendASCII(temp_name);
  const size_t temp_size = 64 << 10;  // 64 KiB

  ASSERT_TRUE(GlobalHistogramAllocator::CreateSpareFile(temp_file, temp_size));

  File file(temp_file, File::FLAG_OPEN | File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());
  EXPECT_EQ(static_cast<int64_t>(temp_size), file.GetLength());

  char buffer[256];
  for (size_t pos = 0; pos < temp_size; pos += sizeof(buffer)) {
    ASSERT_TRUE(
        file.ReadAtCurrentPosAndCheck(as_writable_bytes(base::span(buffer))));
    for (char i : buffer) {
      EXPECT_EQ(0, i);
    }
  }
}

TEST_F(PersistentHistogramAllocatorTest, StatisticsRecorderMerge) {
  static constexpr char LinearHistogramName[] = "SRTLinearHistogram";
  static constexpr char SparseHistogramName[] = "SRTSparseHistogram";

  const size_t global_sr_initial_histogram_count =
      StatisticsRecorder::GetHistogramCount();
  const size_t global_sr_initial_bucket_ranges_count =
      StatisticsRecorder::GetBucketRanges().size();

  // We will create three histograms in this test,: two explicitly, and one
  // implicitly when we merge multi-sample histogram data.
  constexpr size_t kNumHistogramsCreated = 3;

  // Create a local StatisticsRecorder in which the newly created histogram
  // will be recorded. The global allocator must be replaced after because the
  // act of releasing will cause the active SR to forget about all histograms
  // in the released memory.
  std::unique_ptr<StatisticsRecorder> local_sr =
      StatisticsRecorder::CreateTemporaryForTesting();
  EXPECT_EQ(0U, StatisticsRecorder::GetHistogramCount());
  GlobalHistogramAllocator* old_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  GlobalHistogramAllocator::CreateWithLocalMemory(kAllocatorMemorySize, 0, "");
  ASSERT_TRUE(GlobalHistogramAllocator::Get());
  PersistentSampleVector::ResetMountExistingCountsStorageResultForTesting();

  // Create a linear histogram for merge testing.
  HistogramBase* histogram1 = LinearHistogram::FactoryGet(
      LinearHistogramName, 1, 10, 10, HistogramBase::kUmaTargetedHistogramFlag);
  ASSERT_TRUE(histogram1);
  EXPECT_EQ(1U, StatisticsRecorder::GetHistogramCount());
  histogram1->Add(3);
  histogram1->Add(1);
  histogram1->Add(4);
  histogram1->AddCount(1, 4);
  histogram1->Add(6);

  // Create a sparse histogram for merge testing.
  HistogramBase* histogram2 = SparseHistogram::FactoryGet(
      SparseHistogramName, HistogramBase::kUmaTargetedHistogramFlag);
  ASSERT_TRUE(histogram2);
  EXPECT_EQ(2U, StatisticsRecorder::GetHistogramCount());
  histogram2->Add(3);
  histogram2->Add(1);
  histogram2->Add(4);
  histogram2->AddCount(1, 4);
  histogram2->Add(6);

  // Destroy the local SR and ensure that we're back to the initial state and
  // restore the global allocator. Histograms created in the local SR will
  // become unmanaged.
  GlobalHistogramAllocator* new_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  local_sr.reset();
  EXPECT_EQ(global_sr_initial_histogram_count,
            StatisticsRecorder::GetHistogramCount());
  EXPECT_EQ(global_sr_initial_bucket_ranges_count,
            StatisticsRecorder::GetBucketRanges().size());
  GlobalHistogramAllocator::Set(old_allocator);
  PersistentSampleVector::ResetMountExistingCountsStorageResultForTesting();

  // Create a "recovery" allocator using the same memory as the local one.
  PersistentHistogramAllocator recovery1(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(new_allocator->memory_allocator()->data()),
          new_allocator->memory_allocator()->size(), 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator histogram_iter1(&recovery1);

  // Get the histograms that were created locally (and forgotten) and merge
  // them into the global SR. New objects will be created.
  std::unique_ptr<HistogramBase> recovered;
  while (true) {
    recovered = histogram_iter1.GetNext();
    if (!recovered) {
      break;
    }

    recovery1.MergeHistogramDeltaToStatisticsRecorder(recovered.get(),
                                                      /*name_override=*/"");
    HistogramBase* found =
        StatisticsRecorder::FindHistogram(recovered->histogram_name());
    EXPECT_NE(recovered.get(), found);
  }

  // Verify that the histograms were merged into the global SR. The test has
  // created two histograms above, plus another internal histogram tracking
  // the success/failure of reading non-sparse persistent histogram sample
  // vector data, for a total of 3 histograms.
  EXPECT_EQ(global_sr_initial_histogram_count + kNumHistogramsCreated,
            StatisticsRecorder::GetHistogramCount());

  // Check the merged histograms for accuracy.
  HistogramBase* found = StatisticsRecorder::FindHistogram(LinearHistogramName);
  ASSERT_TRUE(found);
  std::unique_ptr<HistogramSamples> snapshot = found->SnapshotSamples();
  EXPECT_EQ(found->SnapshotSamples()->TotalCount(), snapshot->TotalCount());
  EXPECT_EQ(1, snapshot->GetCount(3));
  EXPECT_EQ(5, snapshot->GetCount(1));
  EXPECT_EQ(1, snapshot->GetCount(4));
  EXPECT_EQ(1, snapshot->GetCount(6));

  found = StatisticsRecorder::FindHistogram(SparseHistogramName);
  ASSERT_TRUE(found);
  snapshot = found->SnapshotSamples();
  EXPECT_EQ(found->SnapshotSamples()->TotalCount(), snapshot->TotalCount());
  EXPECT_EQ(1, snapshot->GetCount(3));
  EXPECT_EQ(5, snapshot->GetCount(1));
  EXPECT_EQ(1, snapshot->GetCount(4));
  EXPECT_EQ(1, snapshot->GetCount(6));

  // kMountExistingCountsStorageResult will have exactly one sample for the
  // linear histogram: One sample for the in-flight, but not logged/snapshotted
  // sample vector; zero samples for the logged/shapshotted sample vector (which
  // has no samples written to it yet),
  found = StatisticsRecorder::FindHistogram(kMountExistingCountsStorageResult);
  ASSERT_TRUE(found);
  snapshot = found->SnapshotSamples();
  EXPECT_EQ(1, snapshot->TotalCount());
  EXPECT_EQ(1, snapshot->GetCount(0));  // We expect to have logged kSuccess

  // Verify that the LinearHistogram's BucketRanges was registered with the
  // global SR since the recovery allocator does not specify a custom
  // RangesManager.
  ASSERT_EQ(global_sr_initial_bucket_ranges_count + 2,
            StatisticsRecorder::GetBucketRanges().size());

  // Perform additional histogram increments.
  histogram1->AddCount(1, 3);
  histogram1->Add(6);
  histogram2->AddCount(1, 3);
  histogram2->Add(7);

  // Do another merge.
  PersistentHistogramAllocator recovery2(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(new_allocator->memory_allocator()->data()),
          new_allocator->memory_allocator()->size(), 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator histogram_iter2(&recovery2);
  while (true) {
    recovered = histogram_iter2.GetNext();
    if (!recovered) {
      break;
    }
    recovery2.MergeHistogramDeltaToStatisticsRecorder(recovered.get(),
                                                      /*name_override=*/"");
  }
  EXPECT_EQ(global_sr_initial_histogram_count + kNumHistogramsCreated,
            StatisticsRecorder::GetHistogramCount());

  // And verify.
  found = StatisticsRecorder::FindHistogram(LinearHistogramName);
  snapshot = found->SnapshotSamples();
  EXPECT_EQ(found->SnapshotSamples()->TotalCount(), snapshot->TotalCount());
  EXPECT_EQ(1, snapshot->GetCount(3));
  EXPECT_EQ(8, snapshot->GetCount(1));
  EXPECT_EQ(1, snapshot->GetCount(4));
  EXPECT_EQ(2, snapshot->GetCount(6));

  found = StatisticsRecorder::FindHistogram(SparseHistogramName);
  snapshot = found->SnapshotSamples();
  EXPECT_EQ(found->SnapshotSamples()->TotalCount(), snapshot->TotalCount());
  EXPECT_EQ(1, snapshot->GetCount(3));
  EXPECT_EQ(8, snapshot->GetCount(1));
  EXPECT_EQ(1, snapshot->GetCount(4));
  EXPECT_EQ(1, snapshot->GetCount(6));
  EXPECT_EQ(1, snapshot->GetCount(7));

  // kMountExistingCountsStorageResult will have exactly three samples for the
  // linear histogram: One sample from the first merge; one sample for the
  // current merge of the in-flight, but not logged/snapshotted sample vector;
  // and, one samples for the logged/shapshotted sample vector (which was
  // populated when the snapshot was taken above).
  found = StatisticsRecorder::FindHistogram(kMountExistingCountsStorageResult);
  snapshot = found->SnapshotSamples();
  EXPECT_EQ(3, snapshot->TotalCount());
  EXPECT_EQ(3, snapshot->GetCount(0));  // kSuccess.
}

TEST_F(PersistentHistogramAllocatorTest,
       AllocateHistogramNameLengthValidation) {
  constexpr size_t kLocalMemorySize = 256 << 10;  // 256 KiB
  PersistentHistogramAllocator local_allocator(
      std::make_unique<LocalPersistentMemoryAllocator>(kLocalMemorySize, 0,
                                                       "AllocNameLengthTest"));

  constexpr PersistentHistogramAllocator::Reference kSentinelRef = 0x12345678u;
  constexpr size_t kMaxValidNameLen = std::numeric_limits<uint16_t>::max() - 1;
  const size_t initial_used = local_allocator.used();

  // Reject empty name, length UINT16_MAX, and length UINT16_MAX + 1, leaving
  // `*ref_ptr` and allocator usage untouched.
  for (const std::string& bad_name :
       {std::string(), std::string(kMaxValidNameLen + 1, 'x'),
        std::string(kMaxValidNameLen + 2, 'x')}) {
    PersistentHistogramAllocator::Reference ref = kSentinelRef;
    EXPECT_EQ(nullptr,
              local_allocator.AllocateHistogram(
                  SPARSE_HISTOGRAM, bad_name, HashMetricName(bad_name), 0, 0,
                  /*bucket_ranges=*/nullptr,
                  HistogramBase::kUmaTargetedHistogramFlag, &ref));
    EXPECT_EQ(kSentinelRef, ref);
    EXPECT_EQ(initial_used, local_allocator.used());
  }

  // Accept minimum valid length (1) and maximum valid length (UINT16_MAX - 1).
  for (const std::string& valid_name :
       {std::string("a"), std::string(kMaxValidNameLen, 'y')}) {
    PersistentHistogramAllocator::Reference ref = 0;
    std::unique_ptr<HistogramBase> histogram =
        local_allocator.AllocateHistogram(
            SPARSE_HISTOGRAM, valid_name, HashMetricName(valid_name), 0, 0,
            /*bucket_ranges=*/nullptr, HistogramBase::kUmaTargetedHistogramFlag,
            &ref);
    ASSERT_TRUE(histogram);
    EXPECT_NE(0u, ref);
    EXPECT_EQ(valid_name, histogram->histogram_name());
  }
}

TEST_F(PersistentHistogramAllocatorTest,
       AllocateHistogramReusesProvidedBucketRanges) {
  GlobalHistogramAllocator* global_allocator = GlobalHistogramAllocator::Get();
  ASSERT_TRUE(global_allocator);

  // Attach a custom RangesManager to verify `AllocateHistogram()` reuses the
  // caller's `bucket_ranges` directly instead of recovering and registering a
  // duplicate `BucketRanges` through `ranges_manager_`.
  RangesManager* ranges_manager = new RangesManager();
  global_allocator->SetRangesManager(ranges_manager);

  auto ranges = std::make_unique<BucketRanges>(4);
  ranges->set_range(0, 0);
  ranges->set_range(1, 1);
  ranges->set_range(2, 10);
  ranges->set_range(3, HistogramBase::kSampleType_MAX);
  ranges->ResetChecksum();
  const BucketRanges* registered_ranges =
      StatisticsRecorder::RegisterOrDeleteDuplicateRanges(ranges.release());

  constexpr std::string_view kName = "ReusedBucketRangesMetric";
  const uint64_t name_hash = HashMetricName(kName);
  PersistentHistogramAllocator::Reference ref = 0;
  std::unique_ptr<HistogramBase> histogram =
      global_allocator->AllocateHistogram(
          HISTOGRAM, kName, name_hash, 1, 10, registered_ranges,
          HistogramBase::kUmaTargetedHistogramFlag, &ref);
  const bool ranges_manager_empty = ranges_manager->GetBucketRanges().empty();
  ranges_manager = nullptr;
  global_allocator->SetRangesManager(nullptr);

  ASSERT_TRUE(histogram);
  EXPECT_NE(0u, ref);
  EXPECT_TRUE(ranges_manager_empty);
  EXPECT_EQ(registered_ranges,
            static_cast<const Histogram*>(histogram.get())->bucket_ranges());
  EXPECT_EQ(name_hash, histogram->name_hash());
  EXPECT_EQ(
      HistogramBase::kUmaTargetedHistogramFlag | HistogramBase::kIsPersistent,
      histogram->flags());
}

TEST_F(PersistentHistogramAllocatorTest,
       AllocateHistogramRejectsInvalidNameHash) {
  GlobalHistogramAllocator* global_allocator = GlobalHistogramAllocator::Get();
  ASSERT_TRUE(global_allocator);

  constexpr PersistentHistogramAllocator::Reference kSentinelRef = 0x12345678u;
  auto ranges = std::make_unique<BucketRanges>(4);
  ranges->set_range(0, 0);
  ranges->set_range(1, 1);
  ranges->set_range(2, 10);
  ranges->set_range(3, HistogramBase::kSampleType_MAX);
  ranges->ResetChecksum();
  const BucketRanges* registered_ranges =
      StatisticsRecorder::RegisterOrDeleteDuplicateRanges(ranges.release());

  const size_t initial_used = global_allocator->used();

  // Reject `name_hash == 0` for both numeric and sparse histograms without
  // allocating persistent memory or modifying `*ref_ptr`.
  PersistentHistogramAllocator::Reference ref = kSentinelRef;
  EXPECT_EQ(nullptr, global_allocator->AllocateHistogram(
                         HISTOGRAM, "ZeroHashNumeric", /*name_hash=*/0, 1, 10,
                         registered_ranges,
                         HistogramBase::kUmaTargetedHistogramFlag, &ref));
  EXPECT_EQ(kSentinelRef, ref);
  EXPECT_EQ(initial_used, global_allocator->used());

  EXPECT_EQ(nullptr, global_allocator->AllocateHistogram(
                         SPARSE_HISTOGRAM, "ZeroHashSparse", /*name_hash=*/0, 0,
                         0, /*bucket_ranges=*/nullptr,
                         HistogramBase::kUmaTargetedHistogramFlag, &ref));
  EXPECT_EQ(kSentinelRef, ref);
  EXPECT_EQ(initial_used, global_allocator->used());

  // Reject `name_hash == UINT64_MAX` for sparse histograms because
  // `logged_metadata.id = name_hash + 1` would wrap to 0.
  EXPECT_EQ(nullptr, global_allocator->AllocateHistogram(
                         SPARSE_HISTOGRAM, "MaxHashSparse",
                         std::numeric_limits<uint64_t>::max(), 0, 0,
                         /*bucket_ranges=*/nullptr,
                         HistogramBase::kUmaTargetedHistogramFlag, &ref));
  EXPECT_EQ(kSentinelRef, ref);
  EXPECT_EQ(initial_used, global_allocator->used());
}

// Verify that when merging histograms from an allocator with the global
// StatisticsRecorder, if the histogram has no samples to be merged, then it
// is skipped (no lookup/registration of the histogram with the SR).
TEST_F(PersistentHistogramAllocatorTest,
       StatisticsRecorderMerge_IsDefinitelyEmpty) {
  const size_t global_sr_initial_histogram_count =
      StatisticsRecorder::GetHistogramCount();
  const size_t global_sr_initial_bucket_ranges_count =
      StatisticsRecorder::GetBucketRanges().size();

  // Create a local StatisticsRecorder in which the newly created histogram
  // will be recorded. The global allocator must be replaced after because the
  // act of releasing will cause the active SR to forget about all histograms
  // in the released memory.
  std::unique_ptr<StatisticsRecorder> local_sr =
      StatisticsRecorder::CreateTemporaryForTesting();
  EXPECT_EQ(0U, StatisticsRecorder::GetHistogramCount());
  GlobalHistogramAllocator* old_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  GlobalHistogramAllocator::CreateWithLocalMemory(kAllocatorMemorySize, 0, "");
  ASSERT_TRUE(GlobalHistogramAllocator::Get());

  // Create a bunch of histograms, and call SnapshotDelta() on all of them so
  // that their next SnapshotDelta() calls return an empty HistogramSamples.
  LinearHistogram::FactoryGet("SRTLinearHistogram1", 1, 10, 10,
                              HistogramBase::kUmaTargetedHistogramFlag);
  HistogramBase* histogram2 =
      LinearHistogram::FactoryGet("SRTLinearHistogram2", 1, 10, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
  histogram2->Add(3);
  histogram2->SnapshotDelta();
  HistogramBase* histogram3 =
      LinearHistogram::FactoryGet("SRTLinearHistogram3", 1, 10, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
  histogram3->Add(1);
  histogram3->Add(10);
  histogram3->SnapshotDelta();
  SparseHistogram::FactoryGet("SRTSparseHistogram1",
                              HistogramBase::kUmaTargetedHistogramFlag);
  HistogramBase* sparse_histogram2 = SparseHistogram::FactoryGet(
      "SRTSparseHistogram2", HistogramBase::kUmaTargetedHistogramFlag);
  sparse_histogram2->Add(3);
  sparse_histogram2->SnapshotDelta();
  HistogramBase* sparse_histogram3 = SparseHistogram::FactoryGet(
      "SRTSparseHistogram3", HistogramBase::kUmaTargetedHistogramFlag);
  sparse_histogram3->Add(1);
  sparse_histogram3->Add(10);
  sparse_histogram3->SnapshotDelta();

  // No histograms have been recovered from "persistent" memory yet, so there
  // are no samples for kMountExistingCountsStorageResult. Just the histograms
  // created above.
  EXPECT_EQ(6U, StatisticsRecorder::GetHistogramCount());

  // Destroy the local SR and ensure that we're back to the initial state and
  // restore the global allocator. Histograms created in the local SR will
  // become unmanaged.
  GlobalHistogramAllocator* new_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  local_sr.reset();
  EXPECT_EQ(global_sr_initial_histogram_count,
            StatisticsRecorder::GetHistogramCount());
  EXPECT_EQ(global_sr_initial_bucket_ranges_count,
            StatisticsRecorder::GetBucketRanges().size());
  GlobalHistogramAllocator::Set(old_allocator);

  // Create a "recovery" allocator using the same memory as the local one.
  PersistentHistogramAllocator recovery1(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(new_allocator->memory_allocator()->data()),
          new_allocator->memory_allocator()->size(), 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator histogram_iter1(&recovery1);

  // Get the histograms that were created locally (and forgotten) and attempt
  // to merge them into the global SR. Since their delta are all empty, nothing
  // should end up being registered with the SR.
  while (true) {
    std::unique_ptr<HistogramBase> recovered = histogram_iter1.GetNext();
    if (!recovered) {
      break;
    }

    recovery1.MergeHistogramDeltaToStatisticsRecorder(recovered.get(),
                                                      /*name_override=*/"");
    HistogramBase* found =
        StatisticsRecorder::FindHistogram(recovered->histogram_name());
    EXPECT_FALSE(found);
  }

  // As mentioned above, all of the previously written histograms have not
  // changed since their snapshot, so we load then discard them. However
  // we record kMountExistingCountsStorageResult for each attempted sample
  // vector recovery, which happens up to twice per histogram: once for the
  // in-flight sample vector and once for the logged/snapshotted sample vector.
  EXPECT_EQ(global_sr_initial_histogram_count + 1,
            StatisticsRecorder::GetHistogramCount());
  HistogramBase* found =
      StatisticsRecorder::FindHistogram(kMountExistingCountsStorageResult);
  ASSERT_TRUE(found);
  auto snapshot = found->SnapshotSamples();
  EXPECT_EQ(2, snapshot->TotalCount());  // 2 for SRTLinearHistogram3
  EXPECT_EQ(2, snapshot->GetCount(0));   // kSuccess.

  // Same as above, but with MergeHistogramFinalDeltaToStatisticsRecorder()
  // instead of MergeHistogramDeltaToStatisticsRecorder().
  PersistentHistogramAllocator recovery2(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(new_allocator->memory_allocator()->data()),
          new_allocator->memory_allocator()->size(), 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator histogram_iter2(&recovery2);
  while (true) {
    std::unique_ptr<HistogramBase> recovered = histogram_iter2.GetNext();
    if (!recovered) {
      break;
    }

    recovery2.MergeHistogramFinalDeltaToStatisticsRecorder(
        recovered.get(), /*name_override=*/"");
    found = StatisticsRecorder::FindHistogram(recovered->histogram_name());
    EXPECT_FALSE(found);
  }
  EXPECT_EQ(global_sr_initial_histogram_count + 1,
            StatisticsRecorder::GetHistogramCount());
}

TEST_F(PersistentHistogramAllocatorTest, MultipleSameSparseHistograms) {
  const std::string kSparseHistogramName = "SRTSparseHistogram";

  // Create a temporary SR so that histograms created during this test aren't
  // leaked to other tests.
  std::unique_ptr<StatisticsRecorder> local_sr =
      StatisticsRecorder::CreateTemporaryForTesting();

  // Create a sparse histogram.
  HistogramBase* sparse = SparseHistogram::FactoryGet(
      kSparseHistogramName, HistogramBase::kUmaTargetedHistogramFlag);

  // Get the sparse histogram that was created above. We should have two
  // distinct objects, but both representing and pointing to the same data.
  PersistentHistogramAllocator::Iterator iter(GlobalHistogramAllocator::Get());
  std::unique_ptr<HistogramBase> sparse2;
  while (true) {
    sparse2 = iter.GetNext();
    if (!sparse2 || kSparseHistogramName == sparse2->histogram_name()) {
      break;
    }
  }
  ASSERT_TRUE(sparse2);
  EXPECT_NE(sparse, sparse2.get());

  // Verify that both objects can coexist, i.e., samples emitted from one can be
  // found by the other and vice versa.
  sparse->AddCount(1, 3);
  std::unique_ptr<HistogramSamples> snapshot =
      sparse->SnapshotUnloggedSamples();
  std::unique_ptr<HistogramSamples> snapshot2 =
      sparse2->SnapshotUnloggedSamples();
  EXPECT_EQ(snapshot->TotalCount(), 3);
  EXPECT_EQ(snapshot2->TotalCount(), 3);
  EXPECT_EQ(snapshot->GetCount(1), 3);
  EXPECT_EQ(snapshot2->GetCount(1), 3);
  snapshot = sparse->SnapshotDelta();
  snapshot2 = sparse2->SnapshotDelta();
  EXPECT_EQ(snapshot->TotalCount(), 3);
  EXPECT_EQ(snapshot2->TotalCount(), 0);
  EXPECT_EQ(snapshot->GetCount(1), 3);
  EXPECT_EQ(snapshot2->GetCount(1), 0);

  sparse2->AddCount(2, 6);
  snapshot = sparse->SnapshotUnloggedSamples();
  snapshot2 = sparse2->SnapshotUnloggedSamples();
  EXPECT_EQ(snapshot->TotalCount(), 6);
  EXPECT_EQ(snapshot2->TotalCount(), 6);
  EXPECT_EQ(snapshot->GetCount(2), 6);
  EXPECT_EQ(snapshot2->GetCount(2), 6);
  snapshot2 = sparse2->SnapshotDelta();
  snapshot = sparse->SnapshotDelta();
  EXPECT_EQ(snapshot->TotalCount(), 0);
  EXPECT_EQ(snapshot2->TotalCount(), 6);
  EXPECT_EQ(snapshot->GetCount(2), 0);
  EXPECT_EQ(snapshot2->GetCount(2), 6);
}

TEST_F(PersistentHistogramAllocatorTest, CustomRangesManager) {
  const char LinearHistogramName[] = "TestLinearHistogram";
  const size_t global_sr_initial_bucket_ranges_count =
      StatisticsRecorder::GetBucketRanges().size();

  // Create a local StatisticsRecorder in which the newly created histogram
  // will be recorded. The global allocator must be replaced after because the
  // act of releasing will cause the active SR to forget about all histograms
  // in the released memory.
  std::unique_ptr<StatisticsRecorder> local_sr =
      StatisticsRecorder::CreateTemporaryForTesting();
  EXPECT_EQ(0U, StatisticsRecorder::GetHistogramCount());
  GlobalHistogramAllocator* old_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  GlobalHistogramAllocator::CreateWithLocalMemory(kAllocatorMemorySize, 0, "");
  ASSERT_TRUE(GlobalHistogramAllocator::Get());

  // Create a linear histogram and verify it is registered with the local SR.
  HistogramBase* histogram = LinearHistogram::FactoryGet(
      LinearHistogramName, /*minimum=*/1, /*maximum=*/10, /*bucket_count=*/10,
      /*flags=*/HistogramBase::kUmaTargetedHistogramFlag);
  ASSERT_TRUE(histogram);
  EXPECT_EQ(1U, StatisticsRecorder::GetHistogramCount());
  histogram->Add(1);

  // Destroy the local SR and ensure that we're back to the initial state and
  // restore the global allocator. The histogram created in the local SR will
  // become unmanaged.
  GlobalHistogramAllocator* new_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  local_sr.reset();
  EXPECT_EQ(global_sr_initial_bucket_ranges_count,
            StatisticsRecorder::GetBucketRanges().size());
  GlobalHistogramAllocator::Set(old_allocator);

  // Create a "recovery" allocator using the same memory as the local one.
  PersistentHistogramAllocator recovery(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(new_allocator->memory_allocator()->data()),
          new_allocator->memory_allocator()->size(), 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));

  // Set a custom RangesManager for the recovery allocator so that the
  // BucketRanges are not registered with the global SR.
  RangesManager* ranges_manager = new RangesManager();
  recovery.SetRangesManager(ranges_manager);
  EXPECT_EQ(0U, ranges_manager->GetBucketRanges().size());

  // Get the histogram that was created locally (and forgotten).
  PersistentHistogramAllocator::Iterator histogram_iter1(&recovery);
  std::unique_ptr<HistogramBase> recovered = histogram_iter1.GetNext();
  ASSERT_TRUE(recovered);

  // Verify that there are no more histograms.
  ASSERT_FALSE(histogram_iter1.GetNext());

  // Expect that the histogram's BucketRanges was not registered with the global
  // statistics recorder since the recovery allocator specifies a custom
  // RangesManager.
  EXPECT_EQ(global_sr_initial_bucket_ranges_count,
            StatisticsRecorder::GetBucketRanges().size());

  EXPECT_EQ(1U, ranges_manager->GetBucketRanges().size());
}

TEST_F(PersistentHistogramAllocatorTest, RangesDeDuplication) {
  // This corresponds to the "ranges_ref" field of the PersistentHistogramData
  // structure defined (privately) inside persistent_histogram_allocator.cc.
  const int kRangesRefIndex = 5;

  // Create two histograms with the same ranges.
  HistogramBase* histogram1 = Histogram::FactoryGet(
      "TestHistogram1", 1, 1000, 10, HistogramBase::kUmaTargetedHistogramFlag);
  HistogramBase* histogram2 = Histogram::FactoryGet(
      "TestHistogram2", 1, 1000, 10, HistogramBase::kUmaTargetedHistogramFlag);
  const uint32_t ranges_ref = static_cast<Histogram*>(histogram1)
                                  ->bucket_ranges()
                                  ->persistent_reference();
  ASSERT_NE(0U, ranges_ref);
  EXPECT_EQ(ranges_ref, static_cast<Histogram*>(histogram2)
                            ->bucket_ranges()
                            ->persistent_reference());

  // Make sure that the persistent data record is also correct. Two histograms
  // will be fetched; other allocations are not "iterable".
  PersistentMemoryAllocator::Iterator iter(allocator_);
  uint32_t type;
  uint32_t ref1 = iter.GetNext(&type);
  uint32_t ref2 = iter.GetNext(&type);
  EXPECT_EQ(0U, iter.GetNext(&type));
  EXPECT_NE(0U, ref1);
  EXPECT_NE(0U, ref2);
  EXPECT_NE(ref1, ref2);

  const uint32_t* data1 =
      allocator_->GetAsArray<uint32_t>(ref1, 0, kRangesRefIndex + 1);
  const uint32_t* data2 =
      allocator_->GetAsArray<uint32_t>(ref2, 0, kRangesRefIndex + 1);
  ASSERT_NE(nullptr, data1);
  ASSERT_NE(nullptr, data2);
  UNSAFE_BUFFERS({
    EXPECT_EQ(ranges_ref, data1[kRangesRefIndex]);
    EXPECT_EQ(ranges_ref, data2[kRangesRefIndex]);
  });
}

TEST_F(PersistentHistogramAllocatorTest, MovePersistentFile) {
  const char temp_name[] = "MovePersistentFileTest.pma";
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath temp_file = temp_dir.GetPath().AppendASCII(temp_name);
  const size_t temp_size = 64 << 10;  // 64 KiB

  // Initialize persistent histogram system with a known file path.
  DestroyPersistentHistogramAllocator();
  GlobalHistogramAllocator::CreateWithFile(temp_file, temp_size, 0, temp_name);
  GlobalHistogramAllocator* allocator = GlobalHistogramAllocator::Get();
  ASSERT_TRUE(allocator->HasPersistentLocation());
  EXPECT_EQ(allocator->GetPersistentLocation(), temp_file);
  EXPECT_TRUE(base::PathExists(temp_file));

  // Move the persistent file to a new directory.
  ScopedTempDir new_temp_dir;
  ASSERT_TRUE(new_temp_dir.CreateUniqueTempDir());
  EXPECT_TRUE(allocator->MovePersistentFile(new_temp_dir.GetPath()));

  // Verify that the persistent file was correctly moved |new_temp_dir|.
  FilePath new_temp_file = new_temp_dir.GetPath().AppendASCII(temp_name);
  ASSERT_TRUE(allocator->HasPersistentLocation());
  EXPECT_EQ(allocator->GetPersistentLocation(), new_temp_file);
  EXPECT_TRUE(base::PathExists(new_temp_file));
  EXPECT_FALSE(base::PathExists(temp_file));

  // Emit a histogram after moving the file.
  const char kHistogramName[] = "MovePersistentFile.Test";
  base::UmaHistogramBoolean(kHistogramName, true);

  // Release the allocator.
  DestroyPersistentHistogramAllocator();

  // Open and read the file in order to verify that |kHistogramName| was written
  // to it even after being moved.
  base::File file(new_temp_file, base::File::FLAG_OPEN | base::File::FLAG_READ);
  base::HeapArray<char> data = base::HeapArray<char>::Uninit(temp_size);
  EXPECT_TRUE(file.ReadAndCheck(/*offset=*/0, as_writable_byte_span(data)));

  // Create an allocator and iterator using the file's data.
  PersistentHistogramAllocator new_file_allocator(
      std::make_unique<PersistentMemoryAllocator>(
          data.data(), temp_size, 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator it(&new_file_allocator);

  // Verify that |kHistogramName| is in the file.
  std::unique_ptr<HistogramBase> histogram;
  bool found_histogram = false;
  while ((histogram = it.GetNext()) != nullptr) {
    if (histogram->histogram_name() == kHistogramName) {
      found_histogram = true;
      break;
    }
  }
  EXPECT_TRUE(found_histogram);
}

TEST_F(PersistentHistogramAllocatorTest, CorruptSparseHistogramMetadataId) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  const size_t kLocalMemorySize = 64 << 10;

  PersistentHistogramAllocator local_allocator(
      std::make_unique<LocalPersistentMemoryAllocator>(kLocalMemorySize, 0,
                                                       "LocalAllocator"));

  const std::string kName = "ManualCorruptSparse";
  uint64_t name_hash = HashMetricName(kName);

  // Allocate memory for PersistentHistogramData + name.
  size_t alloc_size =
      offsetof(PersistentHistogramData, name) + kName.size() + 1;
  PersistentMemoryAllocator::Reference ref =
      local_allocator.memory_allocator()->Allocate(
          alloc_size, PersistentHistogramData::kPersistentTypeId);
  ASSERT_TRUE(ref);

  uint8_t* ptr = local_allocator.memory_allocator()->GetAsArray<uint8_t>(
      ref, PersistentHistogramData::kPersistentTypeId, 1);
  ASSERT_TRUE(ptr);

  auto* histogram_data = reinterpret_cast<PersistentHistogramData*>(ptr);

  // Initialize PersistentHistogramData fields.
  histogram_data->histogram_type = SPARSE_HISTOGRAM;
  histogram_data->flags = HistogramBase::kIsPersistent;
  histogram_data->samples_metadata.id = name_hash;

  // We will set it to name_hash (invalid for sparse) to test the fix.
  histogram_data->logged_metadata.id = name_hash;

  // SAFETY: We manually serialize a corrupt histogram structure into a raw
  // memory block for testing. We allocated `alloc_size` bytes which is
  // guaranteed to be large enough to hold the struct and the name. Copying the
  // name into the buffer is safe because it is bounded by the allocated size.
  UNSAFE_BUFFERS(memcpy(histogram_data->name, kName.c_str(), kName.size() + 1));

  // Try to load it.
  std::unique_ptr<HistogramBase> mutated_histogram =
      local_allocator.GetHistogram(ref);

  // With the fix, it should detect the corruption and return nullptr.
  EXPECT_FALSE(mutated_histogram);

  // Now let's test with valid ID to make sure it works when not corrupt.
  histogram_data->logged_metadata.id = name_hash + 1;  // valid

  std::unique_ptr<HistogramBase> valid_histogram =
      local_allocator.GetHistogram(ref);
  EXPECT_TRUE(valid_histogram);
}

TEST_F(PersistentHistogramAllocatorTest, MergeExemptHistogramWithNameOverride) {
  std::unique_ptr<StatisticsRecorder> local_sr =
      StatisticsRecorder::CreateTemporaryForTesting();
  GlobalHistogramAllocator* old_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  GlobalHistogramAllocator::CreateWithLocalMemory(kAllocatorMemorySize, 0, "");
  ASSERT_TRUE(GlobalHistogramAllocator::Get());

  constexpr int32_t kExemptFlags = HistogramBase::kUmaTargetedHistogramFlag |
                                   HistogramBase::kExemptFromNameMappingFlag;
  Histogram::FactoryGet("OriginalExemptHistogram", 1, 100, 10, kExemptFlags)
      ->Add(5);
  SparseHistogram::FactoryGet("OriginalExemptSparse", kExemptFlags)->Add(7);

  GlobalHistogramAllocator* new_allocator =
      GlobalHistogramAllocator::ReleaseForTesting();
  local_sr.reset();
  GlobalHistogramAllocator::Set(old_allocator);

  PersistentHistogramAllocator recovery(
      std::make_unique<PersistentMemoryAllocator>(
          const_cast<void*>(new_allocator->memory_allocator()->data()),
          new_allocator->memory_allocator()->size(), 0, 0, "",
          PersistentMemoryAllocator::kReadWrite));
  PersistentHistogramAllocator::Iterator hist_iter(&recovery);
  while (std::unique_ptr<HistogramBase> recovered = hist_iter.GetNext()) {
    std::string override_name =
        "Overridden." + std::string(recovered->histogram_name());
    EXPECT_EQ(PersistentHistogramAllocator::MergeResult::kSuccess,
              recovery.MergeHistogramDeltaToStatisticsRecorder(recovered.get(),
                                                               override_name));
  }

  EXPECT_FALSE(StatisticsRecorder::FindHistogram("OriginalExemptHistogram"));
  EXPECT_FALSE(StatisticsRecorder::FindHistogram("OriginalExemptSparse"));

  for (const char* name : {"Overridden.OriginalExemptHistogram",
                           "Overridden.OriginalExemptSparse"}) {
    HistogramBase* merged = StatisticsRecorder::FindHistogram(name);
    ASSERT_TRUE(merged) << name;
    EXPECT_EQ(1, merged->SnapshotSamples()->TotalCount());
    EXPECT_FALSE(merged->HasFlags(HistogramBase::kExemptFromNameMappingFlag));
  }
}

namespace {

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

base::span<char> GetMutableNameArea(
    PersistentHistogramAllocator::PersistentHistogramData* data,
    size_t alloc_size) {
  // SAFETY: `data` points to an allocation of `alloc_size` valid bytes from the
  // persistent memory allocator.
  return UNSAFE_BUFFERS(base::span(reinterpret_cast<char*>(data), alloc_size))
      .subspan<offsetof(PersistentHistogramAllocator::PersistentHistogramData,
                        name)>();
}

base::span<HistogramBase::Sample32> GetMutableRangesSpan(
    PersistentMemoryAllocator* allocator,
    PersistentMemoryAllocator::Reference ranges_ref,
    size_t ranges_size) {
  HistogramBase::Sample32* ranges_data =
      allocator->GetAsArray<HistogramBase::Sample32>(
          ranges_ref, PersistentMemoryAllocator::kTypeIdAny, ranges_size);
  if (!ranges_data) {
    return {};
  }
  // SAFETY: `GetAsArray()` guarantees `ranges_size` valid elements at
  // `ranges_data`.
  return UNSAFE_BUFFERS(base::span(ranges_data, ranges_size));
}

PersistentHistogramAllocator::PersistentHistogramData*
AllocateRawSparseHistogram(PersistentHistogramAllocator& allocator,
                           size_t requested_name_bytes,
                           PersistentMemoryAllocator::Reference* out_ref,
                           size_t* out_alloc_size) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;
  constexpr size_t kNameOffset = offsetof(PersistentHistogramData, name);
  const size_t alloc_bytes = std::max(sizeof(PersistentHistogramData),
                                      kNameOffset + requested_name_bytes);
  PersistentMemoryAllocator::Reference ref =
      allocator.memory_allocator()->Allocate(
          alloc_bytes, PersistentHistogramData::kPersistentTypeId);
  if (!ref) {
    return nullptr;
  }
  *out_ref = ref;
  return allocator.memory_allocator()->GetAsObject<PersistentHistogramData>(
      ref, out_alloc_size);
}

PersistentHistogramAllocator::PersistentHistogramData* InitRawSparseHistogram(
    PersistentHistogramAllocator& allocator,
    std::string_view name,
    PersistentMemoryAllocator::Reference* out_ref,
    size_t* out_alloc_size) {
  PersistentHistogramAllocator::PersistentHistogramData* data =
      AllocateRawSparseHistogram(allocator, name.size() + 1, out_ref,
                                 out_alloc_size);
  if (!data) {
    return nullptr;
  }
  data->histogram_type = SPARSE_HISTOGRAM;
  data->flags = HistogramBase::kIsPersistent;
  const uint64_t hash = HashMetricName(name);
  data->samples_metadata.id = hash;
  data->logged_metadata.id = hash + 1;
  base::span<char> name_area = GetMutableNameArea(data, *out_alloc_size);
  name_area.copy_prefix_from(name);
  name_area[name.size()] = '\0';
  return data;
}

template <typename Fn>
class LambdaDelegate : public DelegateSimpleThread::Delegate {
 public:
  explicit LambdaDelegate(Fn fn) : fn_(std::move(fn)) {}
  void Run() override { fn_(); }

 private:
  Fn fn_;
};

}  // namespace

TEST_F(PersistentHistogramAllocatorTest,
       GetHistogramCopiesNameFromSharedMemory) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  constexpr std::string_view kOriginalHist = "OriginalHistName";
  constexpr std::string_view kMutatedHist = "MutatedHistName!";
  constexpr std::string_view kOriginalSparse = "OriginalSprsName";
  constexpr std::string_view kMutatedSparse = "MutatedSprsName!";
  static_assert(kOriginalHist.size() == kMutatedHist.size());
  static_assert(kOriginalSparse.size() == kMutatedSparse.size());

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator([&] {
        Histogram::FactoryGet(kOriginalHist, 1, 100, 10,
                              HistogramBase::kUmaTargetedHistogramFlag)
            ->Add(42);
        SparseHistogram::FactoryGet(kOriginalSparse,
                                    HistogramBase::kUmaTargetedHistogramFlag)
            ->Add(7);
      });

  const uintptr_t seg_start = reinterpret_cast<uintptr_t>(recovery->data());
  const uintptr_t seg_end = seg_start + recovery->size();

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  size_t recovered_count = 0;
  while (PersistentMemoryAllocator::Reference ref =
             mem_iter.GetNextOfType<PersistentHistogramData>()) {
    std::unique_ptr<HistogramBase> recovered = recovery->GetHistogram(ref);
    ASSERT_TRUE(recovered);
    ++recovered_count;

    const std::string original_name(recovered->histogram_name());
    const uintptr_t name_addr =
        reinterpret_cast<uintptr_t>(recovered->histogram_name().data());
    EXPECT_TRUE(name_addr < seg_start || name_addr >= seg_end);

    size_t alloc_size = 0;
    PersistentHistogramData* data =
        recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(
            ref, &alloc_size);
    ASSERT_TRUE(data);
    base::span<char> name_area = GetMutableNameArea(data, alloc_size);

    const std::string_view mutated =
        (original_name == kOriginalHist) ? kMutatedHist : kMutatedSparse;
    ASSERT_GT(name_area.size(), mutated.size());
    name_area.copy_prefix_from(mutated);
    name_area[mutated.size()] = '\0';

    EXPECT_EQ(original_name, recovered->histogram_name());
    EXPECT_EQ(PersistentHistogramAllocator::MergeResult::kSuccess,
              recovery->MergeHistogramDeltaToStatisticsRecorder(
                  recovered.get(), /*name_override=*/""));
  }
  EXPECT_EQ(2u, recovered_count);

  HistogramBase* merged_hist = StatisticsRecorder::FindHistogram(kOriginalHist);
  ASSERT_TRUE(merged_hist);
  EXPECT_EQ(1, merged_hist->SnapshotSamples()->GetCount(42));

  HistogramBase* merged_sparse =
      StatisticsRecorder::FindHistogram(kOriginalSparse);
  ASSERT_TRUE(merged_sparse);
  EXPECT_EQ(1, merged_sparse->SnapshotSamples()->GetCount(7));

  EXPECT_EQ(nullptr, StatisticsRecorder::FindHistogram(kMutatedHist));
  EXPECT_EQ(nullptr, StatisticsRecorder::FindHistogram(kMutatedSparse));
}

TEST_F(PersistentHistogramAllocatorTest, GetHistogramNameLengthValidation) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;
  constexpr size_t kNameOffset = offsetof(PersistentHistogramData, name);
  constexpr size_t kLocalMemorySize = 256 << 10;  // 256 KiB

  PersistentHistogramAllocator local_allocator(
      std::make_unique<LocalPersistentMemoryAllocator>(kLocalMemorySize, 0,
                                                       "NameLengthTest"));

  // Empty name ("\0") and names exceeding `HistogramBase::kMaxNameLength`
  // (`kMaxNameLength + 1`, `kMaxNameLength + 2`) must be rejected.
  for (const std::string& bad_name :
       {std::string(), std::string(HistogramBase::kMaxNameLength + 1, 'a'),
        std::string(HistogramBase::kMaxNameLength + 2, 'd')}) {
    PersistentMemoryAllocator::Reference ref = 0;
    size_t alloc_size = 0;
    ASSERT_TRUE(
        InitRawSparseHistogram(local_allocator, bad_name, &ref, &alloc_size));
    EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref)) << bad_name.size();
  }

  // Unterminated name (no NUL anywhere in the allocated block) must be
  // rejected.
  {
    PersistentMemoryAllocator::Reference ref = 0;
    size_t alloc_size = 0;
    PersistentHistogramData* data =
        AllocateRawSparseHistogram(local_allocator, 32, &ref, &alloc_size);
    ASSERT_TRUE(data);
    base::span<char> name_area = GetMutableNameArea(data, alloc_size);
    std::ranges::fill(name_area, 'b');
    const uint64_t hash = HashMetricName(base::as_string_view(name_area));
    data->histogram_type = SPARSE_HISTOGRAM;
    data->flags = HistogramBase::kIsPersistent;
    data->samples_metadata.id = hash;
    data->logged_metadata.id = hash + 1;

    EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));
  }

  // NUL located at the final byte of the allocation (7-byte name in an 8-byte
  // name_area) must be accepted.
  {
    constexpr std::string_view kExactFitName = "1234567";
    PersistentMemoryAllocator::Reference ref = 0;
    size_t alloc_size = 0;
    ASSERT_TRUE(InitRawSparseHistogram(local_allocator, kExactFitName, &ref,
                                       &alloc_size));
    ASSERT_EQ(sizeof(PersistentHistogramData), alloc_size);
    ASSERT_EQ(kExactFitName.size() + 1, alloc_size - kNameOffset);
    std::unique_ptr<HistogramBase> histogram =
        local_allocator.GetHistogram(ref);
    ASSERT_TRUE(histogram);
    EXPECT_EQ(kExactFitName, histogram->histogram_name());
  }

  // Minimum valid length (1), max inline buffer length (256), first
  // heap-spill length (257), and maximum valid length
  // (`HistogramBase::kMaxNameLength`) must all be accepted.
  for (const std::string& valid_name :
       {std::string("z"), std::string(256, 'm'), std::string(257, 'm'),
        std::string(HistogramBase::kMaxNameLength, 'c')}) {
    PersistentMemoryAllocator::Reference ref = 0;
    size_t alloc_size = 0;
    ASSERT_TRUE(
        InitRawSparseHistogram(local_allocator, valid_name, &ref, &alloc_size));
    std::unique_ptr<HistogramBase> histogram =
        local_allocator.GetHistogram(ref);
    ASSERT_TRUE(histogram) << valid_name.size();
    EXPECT_EQ(valid_name.size(), histogram->histogram_name().size());
    EXPECT_EQ(valid_name, histogram->histogram_name());
  }
}

TEST_F(PersistentHistogramAllocatorTest, GetHistogramUtf8NameValidation) {
  PersistentHistogramAllocator local_allocator(
      std::make_unique<LocalPersistentMemoryAllocator>(kAllocatorMemorySize, 0,
                                                       "Utf8ValidationTest"));

  // Invalid UTF-8 bytes must be rejected.
  {
    constexpr std::string_view kInvalidUtf8 = "\xFF\xFE\x80";
    ASSERT_FALSE(IsStringUTF8(kInvalidUtf8));

    PersistentMemoryAllocator::Reference ref = 0;
    size_t alloc_size = 0;
    ASSERT_TRUE(InitRawSparseHistogram(local_allocator, kInvalidUtf8, &ref,
                                       &alloc_size));
    EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));
  }

  // Valid non-ASCII UTF-8 bytes must be accepted.
  {
    constexpr std::string_view kValidUtf8 = "Metric_\xC3\xA9";
    ASSERT_TRUE(IsStringUTF8(kValidUtf8));

    PersistentMemoryAllocator::Reference ref = 0;
    size_t alloc_size = 0;
    ASSERT_TRUE(
        InitRawSparseHistogram(local_allocator, kValidUtf8, &ref, &alloc_size));
    std::unique_ptr<HistogramBase> histogram =
        local_allocator.GetHistogram(ref);
    ASSERT_TRUE(histogram);
    EXPECT_EQ(kValidUtf8, histogram->histogram_name());
  }
}

TEST_F(PersistentHistogramAllocatorTest, GetHistogramRejectsEmbeddedNul) {
  PersistentHistogramAllocator local_allocator(
      std::make_unique<LocalPersistentMemoryAllocator>(kAllocatorMemorySize, 0,
                                                       "NulCheckTest"));

  // Embedded NUL: "Foo\0Bar" with samples_metadata.id matching the full 7-byte
  // string must be rejected because scanning stops at the first NUL ("Foo").
  constexpr std::string_view kEmbeddedNul =
      base::MakeStringViewWithNulChars("Foo\0Bar");
  PersistentMemoryAllocator::Reference ref = 0;
  size_t alloc_size = 0;
  ASSERT_TRUE(
      InitRawSparseHistogram(local_allocator, kEmbeddedNul, &ref, &alloc_size));
  EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));
}

TEST_F(PersistentHistogramAllocatorTest, GetHistogramConcurrentNameMutation) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  constexpr std::string_view kNameA = "ConcurrentMetricA";
  constexpr std::string_view kNameB = "Different_MetricB";
  static_assert(kNameA.size() == kNameB.size());

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator([&] {
        Histogram::FactoryGet(kNameA, 1, 100, 10,
                              HistogramBase::kUmaTargetedHistogramFlag);
      });

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  PersistentMemoryAllocator::Reference ref =
      mem_iter.GetNextOfType<PersistentHistogramData>();
  ASSERT_NE(0u, ref);

  size_t alloc_size = 0;
  PersistentHistogramData* data =
      recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(
          ref, &alloc_size);
  ASSERT_TRUE(data);
  base::span<char> name_area = GetMutableNameArea(data, alloc_size);
  ASSERT_GT(name_area.size(), kNameA.size());

  auto write_name_relaxed = [&](std::string_view name) {
    for (size_t i = 0; i < name.size(); ++i) {
      AtomicStoreRelaxed(name_area[i], name[i]);
    }
  };

  WaitableEvent started;
  std::atomic<bool> stop{false};
  LambdaDelegate delegate([&] {
    size_t iteration = 0;
    do {
      const bool use_b = (iteration & 1u) != 0;
      write_name_relaxed(use_b ? kNameB : kNameA);
      if (++iteration == 1) {
        started.Signal();
      } else if ((iteration & 15u) == 0) {
        PlatformThread::YieldCurrentThread();
      }
    } while (!stop.load(std::memory_order_relaxed));
    // Leave shared memory with `kNameA` so the deterministic post-join check
    // always observes a valid name matching the fixed metadata ID.
    write_name_relaxed(kNameA);
  });
  DelegateSimpleThread mutator(&delegate, "ShmNameMutator");
  mutator.Start();
  started.Wait();

  auto verify_recovered = [&](const HistogramBase& h) {
    const std::string first_read(h.histogram_name());
    const std::string second_read(h.histogram_name());
    EXPECT_EQ(first_read, second_read);
    EXPECT_EQ(kNameA, first_read);
    EXPECT_EQ(HashMetricName(first_read), h.name_hash());
    EXPECT_EQ(HISTOGRAM, h.GetHistogramType());
  };

  size_t success_count = 0;
  for (int i = 0; i < 500 || (success_count == 0 && i < 2000); ++i) {
    std::unique_ptr<HistogramBase> h = recovery->GetHistogram(ref);
    if (!h) {
      if (i >= 500) {
        PlatformThread::YieldCurrentThread();
      }
      continue;
    }
    ++success_count;
    verify_recovered(*h);
  }

  stop.store(true, std::memory_order_relaxed);
  mutator.Join();

  // Verify recovery succeeds deterministically after the mutator restores
  // `kNameA` and exits.
  std::unique_ptr<HistogramBase> final_h = recovery->GetHistogram(ref);
  ASSERT_TRUE(final_h);
  verify_recovered(*final_h);
}

TEST_F(PersistentHistogramAllocatorTest, IteratorGetNextWithUnloggedSamples) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator([] {
        constexpr int32_t kUma = HistogramBase::kUmaTargetedHistogramFlag;
        Histogram::FactoryGet("SingleSample", 1, 100, 10, kUma)->Add(5);
        Histogram::FactoryGet("NeverRecorded", 1, 100, 10, kUma);
        HistogramBase* multi =
            Histogram::FactoryGet("MultiBucket", 1, 100, 10, kUma);
        multi->Add(5);
        multi->Add(50);
        SparseHistogram::FactoryGet("EmptySparse", kUma);
        Histogram::FactoryGet("ZeroValue", 1, 100, 10, kUma)->Add(0);
        Histogram::FactoryGet("InFlightSingle", 1, 100, 10, kUma)->Add(7);
        SparseHistogram::FactoryGet("ActiveSparse", kUma)->Add(11);
      });

  PersistentMemoryAllocator::Reference single_ref = 0;
  PersistentMemoryAllocator::Reference multi_ref = 0;
  PersistentMemoryAllocator::Reference empty_sparse_ref = 0;
  PersistentMemoryAllocator::Reference active_sparse_ref = 0;
  PersistentHistogramData* in_flight_data = nullptr;
  {
    PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
    while (PersistentMemoryAllocator::Reference ref =
               mem_iter.GetNextOfType<PersistentHistogramData>()) {
      std::unique_ptr<HistogramBase> h = recovery->GetHistogram(ref);
      ASSERT_TRUE(h);
      if (h->histogram_name() == "SingleSample") {
        single_ref = ref;
      } else if (h->histogram_name() == "MultiBucket") {
        multi_ref = ref;
      } else if (h->histogram_name() == "EmptySparse") {
        empty_sparse_ref = ref;
      } else if (h->histogram_name() == "ActiveSparse") {
        active_sparse_ref = ref;
      } else if (h->histogram_name() == "InFlightSingle") {
        in_flight_data =
            recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(
                ref);
      }
    }
  }
  ASSERT_NE(0u, single_ref);
  ASSERT_NE(0u, multi_ref);
  ASSERT_NE(0u, empty_sparse_ref);
  ASSERT_NE(0u, active_sparse_ref);
  ASSERT_TRUE(in_flight_data);

  // Simulate an in-flight `AccumulateSingleSample()` where `single_sample`
  // has been updated before `IncreaseSumAndCount()` increments
  // `redundant_count`.
  ASSERT_EQ(1u, in_flight_data->samples_metadata.single_sample.Load().count);
  subtle::NoBarrier_Store(&in_flight_data->samples_metadata.redundant_count, 0);

  auto collect_names = [&](bool only_unlogged) {
    std::vector<std::string> names;
    PersistentHistogramAllocator::Iterator iter(recovery.get());
    while (std::unique_ptr<HistogramBase> h =
               only_unlogged ? iter.GetNextWithUnloggedSamples()
                             : iter.GetNext()) {
      names.emplace_back(h->histogram_name());
    }
    return names;
  };

  // `GetNext()` returns all 7 histograms, whereas
  // `GetNextWithUnloggedSamples()` skips the empty records in the middle
  // (`NeverRecorded`, `EmptySparse`) while keeping `ZeroValue` (`sum == 0`,
  // `redundant_count == 1`) and `InFlightSingle` (`redundant_count == 0`,
  // `single_sample.count == 1`).
  EXPECT_THAT(collect_names(/*only_unlogged=*/false),
              testing::UnorderedElementsAre(
                  "SingleSample", "NeverRecorded", "MultiBucket", "EmptySparse",
                  "ZeroValue", "InFlightSingle", "ActiveSparse"));
  EXPECT_THAT(
      collect_names(/*only_unlogged=*/true),
      testing::UnorderedElementsAre("SingleSample", "MultiBucket", "ZeroValue",
                                    "InFlightSingle", "ActiveSparse"));

  // Merge all unlogged deltas; afterward, every histogram (including
  // `MultiBucket` whose `single_sample` is disabled) must be skipped by
  // `GetNextWithUnloggedSamples()`, while `GetNext()` still visits all 7.
  {
    PersistentHistogramAllocator::Iterator iter(recovery.get());
    while (std::unique_ptr<HistogramBase> h =
               iter.GetNextWithUnloggedSamples()) {
      EXPECT_EQ(PersistentHistogramAllocator::MergeResult::kSuccess,
                recovery->MergeHistogramDeltaToStatisticsRecorder(
                    h.get(), /*name_override=*/""));
    }
  }
  EXPECT_THAT(collect_names(/*only_unlogged=*/true), testing::IsEmpty());
  EXPECT_EQ(7u, collect_names(/*only_unlogged=*/false).size());

  // Adding fresh samples to previously-merged regular and sparse histograms
  // makes them visible again to `GetNextWithUnloggedSamples()`.
  recovery->GetHistogram(single_ref)->Add(5);
  recovery->GetHistogram(multi_ref)->Add(25);
  recovery->GetHistogram(empty_sparse_ref)->Add(19);
  recovery->GetHistogram(active_sparse_ref)->Add(23);

  EXPECT_THAT(collect_names(/*only_unlogged=*/true),
              testing::UnorderedElementsAre("SingleSample", "MultiBucket",
                                            "EmptySparse", "ActiveSparse"));
}

TEST_F(PersistentHistogramAllocatorTest, GetHistogramCachesMetadataIdsLocally) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator([] {
        Histogram::FactoryGet("CachedIdHistogram", 1, 100, 10,
                              HistogramBase::kUmaTargetedHistogramFlag)
            ->Add(10);
        SparseHistogram::FactoryGet("CachedIdSparse",
                                    HistogramBase::kUmaTargetedHistogramFlag)
            ->Add(20);
      });

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  size_t recovered_count = 0;
  while (PersistentMemoryAllocator::Reference ref =
             mem_iter.GetNextOfType<PersistentHistogramData>()) {
    std::unique_ptr<HistogramBase> recovered = recovery->GetHistogram(ref);
    ASSERT_TRUE(recovered);
    ++recovered_count;

    const uint64_t expected_hash = HashMetricName(recovered->histogram_name());
    const bool is_sparse = (recovered->GetHistogramType() == SPARSE_HISTOGRAM);
    EXPECT_EQ(expected_hash, recovered->name_hash());

    PersistentHistogramData* data =
        recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(ref);
    ASSERT_TRUE(data);
    data->samples_metadata.id = 0xDEADBEEF12345678ULL;
    data->logged_metadata.id = 0xCAFEBABE87654321ULL;

    EXPECT_EQ(expected_hash, recovered->name_hash());
    std::unique_ptr<HistogramSamples> all_samples =
        recovered->SnapshotSamples();
    EXPECT_EQ(expected_hash, all_samples->id());
    EXPECT_EQ(1, all_samples->TotalCount());

    std::unique_ptr<HistogramSamples> delta = recovered->SnapshotDelta();
    EXPECT_EQ(expected_hash, delta->id());
    EXPECT_EQ(1, delta->TotalCount());

    recovered->Add(30);
    EXPECT_EQ(PersistentHistogramAllocator::MergeResult::kSuccess,
              recovery->MergeHistogramDeltaToStatisticsRecorder(
                  recovered.get(), /*name_override=*/""));

    HistogramBase* merged =
        StatisticsRecorder::FindHistogram(recovered->histogram_name());
    ASSERT_TRUE(merged);
    EXPECT_EQ(expected_hash, merged->name_hash());
    EXPECT_EQ(1, merged->SnapshotSamples()->GetCount(30));

    recovered->Add(40);
    std::unique_ptr<HistogramSamples> final_delta =
        recovered->SnapshotFinalDelta();
    EXPECT_EQ(expected_hash, final_delta->id());
    EXPECT_EQ(1, final_delta->GetCount(40));

    // For SparseHistogram, restore the persistent metadata IDs and re-recover
    // from a fresh allocator to verify that logged samples (20 and 30) were
    // persisted under the cached `expected_hash + 1` rather than the mutated
    // `0xCAFEBABE87654321ULL`.
    if (is_sparse) {
      data->samples_metadata.id = expected_hash;
      data->logged_metadata.id = expected_hash + 1;

      std::unique_ptr<PersistentHistogramAllocator> recovery2 =
          WrapAllocatorMemoryReadWrite(recovery->memory_allocator());
      std::unique_ptr<HistogramBase> re_recovered =
          recovery2->GetHistogram(ref);
      ASSERT_TRUE(re_recovered);
      std::unique_ptr<HistogramSamples> re_all =
          re_recovered->SnapshotSamples();
      EXPECT_EQ(1, re_all->GetCount(20));
      EXPECT_EQ(1, re_all->GetCount(30));
      EXPECT_EQ(1, re_all->GetCount(40));
    }
  }
  EXPECT_EQ(2u, recovered_count);
}

TEST_F(PersistentHistogramAllocatorTest,
       GetHistogramRejectsInvalidMetadataIds) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  PersistentHistogramAllocator local_allocator(
      std::make_unique<LocalPersistentMemoryAllocator>(
          kAllocatorMemorySize, 0, "InvalidMetadataIdsTest"));

  PersistentMemoryAllocator::Reference ref = 0;
  size_t alloc_size = 0;
  PersistentHistogramData* data = InitRawSparseHistogram(
      local_allocator, "InvalidMetadataIds", &ref, &alloc_size);
  ASSERT_TRUE(data);
  const uint64_t valid_hash = data->samples_metadata.id;

  // Reject `samples_id == 0`.
  data->samples_metadata.id = 0;
  data->logged_metadata.id = 1;
  EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));

  // Reject `logged_id == 0`.
  data->samples_metadata.id = valid_hash;
  data->logged_metadata.id = 0;
  EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));

  // Reject `samples_id == UINT64_MAX`, where sparse `expected_logged_id`
  // wraps to 0.
  data->samples_metadata.id = std::numeric_limits<uint64_t>::max();
  data->logged_metadata.id = 0;
  EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));

  data->logged_metadata.id = 1;
  EXPECT_EQ(nullptr, local_allocator.GetHistogram(ref));

  // Restoring the valid metadata IDs allows recovery to succeed.
  data->samples_metadata.id = valid_hash;
  data->logged_metadata.id = valid_hash + 1;
  EXPECT_NE(nullptr, local_allocator.GetHistogram(ref));
}

TEST_F(PersistentHistogramAllocatorTest,
       GetHistogramRejectsInvalidHistogramType) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator(
          [] {
            Histogram::FactoryGet("InvalidTypeMetric", 1, 100, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
          },
          /*use_local_ranges_manager=*/true);

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  PersistentMemoryAllocator::Reference ref =
      mem_iter.GetNextOfType<PersistentHistogramData>();
  ASSERT_NE(0u, ref);

  // Baseline histogram (with valid `ranges_ref`, `bucket_count`, `minimum`,
  // `maximum`, and `ranges_checksum`) recovers cleanly.
  ASSERT_NE(nullptr, recovery->GetHistogram(ref));

  PersistentHistogramData* data =
      recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(ref);
  ASSERT_TRUE(data);

  for (int32_t invalid_type : {static_cast<int32_t>(DUMMY_HISTOGRAM), -1,
                               std::numeric_limits<int32_t>::min(), 999}) {
    data->histogram_type = invalid_type;
    EXPECT_EQ(nullptr, recovery->GetHistogram(ref)) << invalid_type;
  }
}

TEST_F(PersistentHistogramAllocatorTest,
       GetHistogramMasksInvalidAndProcessLocalFlags) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator(
          [] {
            Histogram::FactoryGet("FlagMaskNumeric", 1, 100, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
            SparseHistogram::FactoryGet(
                "FlagMaskSparse", HistogramBase::kUmaTargetedHistogramFlag);
          },
          /*use_local_ranges_manager=*/true);

  constexpr int32_t kValidPersistentFlags =
      HistogramBase::kUmaTargetedHistogramFlag |
      HistogramBase::kUmaStabilityHistogramFlag | HistogramBase::kIsPersistent |
      HistogramBase::kExemptFromNameMappingFlag;
  constexpr int32_t kDisallowedFlags = static_cast<int32_t>(
      uint32_t{HistogramBase::kCallbackExists} |
      uint32_t{HistogramBase::kIPCSerializationSourceFlag} |
      0x80u |        // Retired `kPumaRcTargetedHistogramFlag`.
      0x4u | 0x8u |  // Undefined low bits.
      0x200u | (1u << 15) | 0xFFFF0000u);

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  size_t checked_count = 0;
  while (PersistentMemoryAllocator::Reference ref =
             mem_iter.GetNextOfType<PersistentHistogramData>()) {
    PersistentHistogramData* data =
        recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(ref);
    ASSERT_TRUE(data);
    ++checked_count;

    // Process-local, legacy, and undefined/high bits are masked out while valid
    // persistent flags are preserved.
    data->flags = kValidPersistentFlags | kDisallowedFlags;
    std::unique_ptr<HistogramBase> recovered = recovery->GetHistogram(ref);
    ASSERT_TRUE(recovered);
    EXPECT_EQ(kValidPersistentFlags, recovered->flags());
    EXPECT_FALSE(recovered->HasFlags(HistogramBase::kCallbackExists));
    EXPECT_FALSE(
        recovered->HasFlags(HistogramBase::kIPCSerializationSourceFlag));
    EXPECT_EQ(0, recovered->flags() & 0x80);
    EXPECT_EQ(0, recovered->flags() & ~HistogramBase::kAllFlags);

    // If only disallowed bits are set, recovery yields `kNoFlags`.
    data->flags = kDisallowedFlags;
    std::unique_ptr<HistogramBase> stripped = recovery->GetHistogram(ref);
    ASSERT_TRUE(stripped);
    EXPECT_EQ(HistogramBase::kNoFlags, stripped->flags());
  }
  EXPECT_EQ(2u, checked_count);
}

TEST_F(PersistentHistogramAllocatorTest,
       GetHistogramRejectsInvalidBucketRanges) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator(
          [] {
            Histogram::FactoryGet("InvalidRangesMetric", 2, 100, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
          },
          /*use_local_ranges_manager=*/true);

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  PersistentMemoryAllocator::Reference ref =
      mem_iter.GetNextOfType<PersistentHistogramData>();
  ASSERT_NE(0u, ref);
  ASSERT_NE(nullptr, recovery->GetHistogram(ref));

  PersistentHistogramData* data =
      recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(ref);
  ASSERT_TRUE(data);
  const size_t ranges_size = data->bucket_count + 1;
  base::span<HistogramBase::Sample32> ranges_span = GetMutableRangesSpan(
      recovery->memory_allocator(), data->ranges_ref, ranges_size);
  ASSERT_EQ(ranges_size, ranges_span.size());
  ASSERT_GE(ranges_size, 4u);
  const uint32_t valid_checksum = data->ranges_checksum;

  auto update_checksum = [&] {
    data->ranges_checksum = BucketRanges::CalculateChecksum(ranges_span);
  };

  // Reject `range(0) != 0` even when non-negative, strictly increasing
  // (`1 < minimum`), and checksum-valid, as well as negative `range(0)`.
  ranges_span[0] = 1;
  update_checksum();
  EXPECT_EQ(nullptr, recovery->GetHistogram(ref));
  ranges_span[0] = -1;
  update_checksum();
  EXPECT_EQ(nullptr, recovery->GetHistogram(ref));
  ranges_span[0] = 0;

  // Reject duplicate or decreasing interior ranges even with a valid checksum.
  const HistogramBase::Sample32 valid_interior = ranges_span[2];
  ranges_span[2] = ranges_span[1];
  update_checksum();
  EXPECT_EQ(nullptr, recovery->GetHistogram(ref));
  ranges_span[2] = ranges_span[1] - 1;
  update_checksum();
  EXPECT_EQ(nullptr, recovery->GetHistogram(ref));
  ranges_span[2] = valid_interior;

  // Reject `range(bucket_count) != kSampleType_MAX` even when strictly
  // increasing with a valid checksum and matching `minimum`/`maximum`.
  ranges_span[data->bucket_count] = data->maximum + 1;
  update_checksum();
  EXPECT_EQ(nullptr, recovery->GetHistogram(ref));

  // Restoring the sentinel endpoints and checksum allows recovery to succeed.
  ranges_span[data->bucket_count] = HistogramBase::kSampleType_MAX;
  data->ranges_checksum = valid_checksum;
  EXPECT_NE(nullptr, recovery->GetHistogram(ref));

  // Reject `bucket_count == UINT32_MAX` cleanly without uint32_t overflow.
  const uint32_t valid_bucket_count = data->bucket_count;
  data->bucket_count = std::numeric_limits<uint32_t>::max();
  EXPECT_EQ(nullptr, recovery->GetHistogram(ref));
  data->bucket_count = valid_bucket_count;
  EXPECT_NE(nullptr, recovery->GetHistogram(ref));
}

TEST_F(PersistentHistogramAllocatorTest,
       GetHistogramConcurrentSharedMemoryMutation) {
  using PersistentHistogramData =
      PersistentHistogramAllocator::PersistentHistogramData;

  constexpr std::string_view kNameA = "ConcurrentMetricA";
  constexpr std::string_view kNameB = "Different_MetricB";
  static_assert(kNameA.size() == kNameB.size());
  const uint64_t hash_a = HashMetricName(kNameA);
  const uint64_t hash_b = HashMetricName(kNameB);

  std::unique_ptr<PersistentHistogramAllocator> recovery =
      CreateChildRecoveryAllocator(
          [&] {
            Histogram::FactoryGet(kNameA, 1, 100, 10,
                                  HistogramBase::kUmaTargetedHistogramFlag);
          },
          /*use_local_ranges_manager=*/true);

  PersistentMemoryAllocator::Iterator mem_iter(recovery->memory_allocator());
  PersistentMemoryAllocator::Reference ref =
      mem_iter.GetNextOfType<PersistentHistogramData>();
  ASSERT_NE(0u, ref);

  size_t alloc_size = 0;
  PersistentHistogramData* data =
      recovery->memory_allocator()->GetAsObject<PersistentHistogramData>(
          ref, &alloc_size);
  ASSERT_TRUE(data);
  base::span<char> name_area = GetMutableNameArea(data, alloc_size);
  ASSERT_GT(name_area.size(), kNameA.size());

  const int32_t valid_minimum = data->minimum;
  const int32_t valid_maximum = data->maximum;
  const uint32_t valid_bucket_count = data->bucket_count;
  const PersistentMemoryAllocator::Reference valid_ranges_ref =
      data->ranges_ref;
  const uint32_t valid_ranges_checksum = data->ranges_checksum;
  const size_t valid_ranges_size = valid_bucket_count + 1;
  base::span<HistogramBase::Sample32> ranges_span = GetMutableRangesSpan(
      recovery->memory_allocator(), valid_ranges_ref, valid_ranges_size);
  ASSERT_EQ(valid_ranges_size, ranges_span.size());
  const std::vector<HistogramBase::Sample32> valid_ranges(ranges_span.begin(),
                                                          ranges_span.end());

  WaitableEvent started;
  std::atomic<bool> stop{false};
  LambdaDelegate delegate([&] {
    size_t iteration = 0;
    do {
      const bool use_b = (iteration & 1u) != 0;
      const std::string_view target_name = use_b ? kNameB : kNameA;
      const int32_t target_type = use_b ? SPARSE_HISTOGRAM : HISTOGRAM;
      const int32_t target_flags =
          use_b ? (HistogramBase::kUmaTargetedHistogramFlag |
                   HistogramBase::kIsPersistent |
                   HistogramBase::kExemptFromNameMappingFlag)
                : (HistogramBase::kUmaTargetedHistogramFlag |
                   HistogramBase::kIsPersistent);
      const uint64_t target_samples_id = use_b ? hash_b : hash_a;
      const uint64_t target_logged_id = use_b ? hash_b + 1 : hash_a;

      for (size_t i = 0; i < target_name.size(); ++i) {
        AtomicStoreRelaxed(name_area[i], target_name[i]);
      }
      AtomicStoreRelaxed(data->histogram_type, target_type);
      AtomicStoreRelaxed(data->flags, target_flags);
      AtomicStoreRelaxed(data->minimum, use_b ? -5 : valid_minimum);
      AtomicStoreRelaxed(data->maximum, use_b ? 0 : valid_maximum);
      AtomicStoreRelaxed(data->bucket_count, use_b ? 1u : valid_bucket_count);
      AtomicStoreRelaxed(data->ranges_ref, use_b ? 0u : valid_ranges_ref);
      AtomicStoreRelaxed(data->ranges_checksum,
                         use_b ? (valid_ranges_checksum ^ 0xFFFFFFFFu)
                               : valid_ranges_checksum);
      for (size_t i = 0; i < valid_ranges.size(); ++i) {
        const HistogramBase::Sample32 val =
            use_b ? (i == 0 ? -1 : valid_ranges[i] ^ 0x55) : valid_ranges[i];
        AtomicStoreRelaxed(ranges_span[i], val);
      }
      AtomicStoreRelaxed(data->samples_metadata.id, target_samples_id);
      AtomicStoreRelaxed(data->logged_metadata.id, target_logged_id);
      if (++iteration == 1) {
        started.Signal();
      } else if ((iteration & 15u) == 0) {
        PlatformThread::YieldCurrentThread();
      }
    } while (!stop.load(std::memory_order_relaxed));
  });
  DelegateSimpleThread mutator(&delegate, "ShmHistogramMutator");
  mutator.Start();
  started.Wait();

  auto verify_recovered = [&](const HistogramBase& h) {
    const std::string first_read(h.histogram_name());
    const std::string second_read(h.histogram_name());
    EXPECT_EQ(first_read, second_read);
    EXPECT_EQ(HashMetricName(first_read), h.name_hash());
    if (first_read == kNameA) {
      ASSERT_EQ(HISTOGRAM, h.GetHistogramType());
      const auto& hist = static_cast<const Histogram&>(h);
      EXPECT_EQ(valid_minimum, hist.declared_min());
      EXPECT_EQ(valid_maximum, hist.declared_max());
      EXPECT_EQ(valid_bucket_count, hist.bucket_count());
      EXPECT_TRUE(hist.bucket_ranges()->HasValidChecksum());
    } else {
      EXPECT_EQ(kNameB, first_read);
      EXPECT_EQ(SPARSE_HISTOGRAM, h.GetHistogramType());
    }
  };

  size_t success_count = 0;
  for (int i = 0; i < 500 || (success_count == 0 && i < 2000); ++i) {
    std::unique_ptr<HistogramBase> h = recovery->GetHistogram(ref);
    if (!h) {
      if (i >= 500) {
        PlatformThread::YieldCurrentThread();
      }
      continue;
    }
    ++success_count;
    verify_recovered(*h);
  }

  stop.store(true, std::memory_order_relaxed);
  mutator.Join();

  // After the mutator exits its do-while loop, shared memory holds a complete
  // consistent state (A or B); verify recovery succeeds deterministically so
  // the test cannot pass vacuously even if every concurrent read saw a torn
  // snapshot on a heavily loaded bot.
  std::unique_ptr<HistogramBase> final_h = recovery->GetHistogram(ref);
  ASSERT_TRUE(final_h);
  verify_recovered(*final_h);
}

}  // namespace base
