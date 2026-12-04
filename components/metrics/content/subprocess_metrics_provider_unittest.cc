// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/content/subprocess_metrics_provider.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/atomicops.h"
#include "base/base64.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/histogram_snapshot_manager.h"
#include "base/metrics/persistent_histogram_allocator.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/metrics/sparse_histogram.h"
#include "base/metrics/statistics_recorder.h"
#include "base/test/bind.h"
#include "components/metrics/mapping/metrics_name_mapper.h"
#include "components/metrics/mapping/metrics_name_mapping.pb.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

namespace metrics {
namespace {

const uint32_t TEST_MEMORY_SIZE = 64 << 10;  // 64 KiB

struct HistogramData {
  const std::string histogram_name;
  const base::HistogramBase::Count32 total_count;
  const int64_t sum;

  HistogramData(std::string_view name,
                base::HistogramBase::Count32 count,
                int64_t sum)
      : histogram_name(name), total_count(count), sum(sum) {}

  bool operator==(const HistogramData& other) const {
    return histogram_name == other.histogram_name &&
           total_count == other.total_count && sum == other.sum;
  }
};

class DeltaRecordingHistogramSnapshotManager
    : public base::HistogramSnapshotManager {
 public:
  DeltaRecordingHistogramSnapshotManager() = default;

  DeltaRecordingHistogramSnapshotManager(
      const DeltaRecordingHistogramSnapshotManager&) = delete;
  DeltaRecordingHistogramSnapshotManager& operator=(
      const DeltaRecordingHistogramSnapshotManager&) = delete;

  ~DeltaRecordingHistogramSnapshotManager() override = default;

  void RecordDelta(const base::HistogramBase& histogram,
                   const base::HistogramSamples& snapshot) override {
    // Only record histograms that start with '_' (e.g., _foo, _bar, _baz) to
    // not record histograms from outside what is being tested.
    if (histogram.histogram_name()[0] == '_') {
      recorded_delta_histograms_.emplace_back(
          histogram.histogram_name(), snapshot.TotalCount(), snapshot.sum());
    }
  }

  const std::vector<HistogramData>& GetRecordedDeltaHistograms() {
    return recorded_delta_histograms_;
  }

 private:
  std::vector<HistogramData> recorded_delta_histograms_;
};

// Same as PersistentHistogramAllocator, but will call a callback on being
// destroyed.
class TestPersistentHistogramAllocator
    : public base::PersistentHistogramAllocator {
 public:
  using base::PersistentHistogramAllocator::PersistentHistogramAllocator;

  TestPersistentHistogramAllocator(const TestPersistentHistogramAllocator&) =
      delete;
  TestPersistentHistogramAllocator& operator=(
      const TestPersistentHistogramAllocator&) = delete;

  ~TestPersistentHistogramAllocator() override {
    if (!destroyed_callback_.is_null()) {
      std::move(destroyed_callback_).Run();
    }
  }

  void SetDestroyedCallback(base::OnceClosure destroyed_callback) {
    destroyed_callback_ = std::move(destroyed_callback);
  }

 private:
  base::OnceClosure destroyed_callback_;
};

}  // namespace

class SubprocessMetricsProviderTest : public testing::Test {
 public:
  SubprocessMetricsProviderTest(const SubprocessMetricsProviderTest&) = delete;
  SubprocessMetricsProviderTest& operator=(
      const SubprocessMetricsProviderTest&) = delete;

 protected:
  SubprocessMetricsProviderTest()
      : task_environment_(
            // Use ThreadPoolExecutionMode::QUEUED so that tests can decide
            // exactly when tasks posted to ThreadPool start running.
            base::test::TaskEnvironment::ThreadPoolExecutionMode::QUEUED) {
    SubprocessMetricsProvider::CreateInstance();

    // Need to recreate a task runner, otherwise it may be a stale one from a
    // previous test (it's possible the global instance is reused across
    // tests).
    RecreateTaskRunnerForTesting();

    // MergeHistogramDeltas needs to be called because it uses a histogram
    // macro which caches a pointer to a histogram. If not done before setting
    // a persistent global allocator, then it would point into memory that
    // will go away.
    SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

    // Create a dedicated StatisticsRecorder for this test.
    test_recorder_ = base::StatisticsRecorder::CreateTemporaryForTesting();

    // Create a global allocator using a block of memory from the heap.
    base::GlobalHistogramAllocator::CreateWithLocalMemory(TEST_MEMORY_SIZE, 0,
                                                          "");
  }

  ~SubprocessMetricsProviderTest() override {
    base::GlobalHistogramAllocator::ReleaseForTesting();
  }

  std::unique_ptr<TestPersistentHistogramAllocator> CreateDuplicateAllocator(
      base::PersistentHistogramAllocator* allocator) {
    // Just wrap around the data segment in-use by the passed allocator.
    return std::make_unique<TestPersistentHistogramAllocator>(
        std::make_unique<base::PersistentMemoryAllocator>(
            const_cast<void*>(allocator->data()), allocator->length(), 0, 0, "",
            base::PersistentMemoryAllocator::kReadWrite));
  }

  std::vector<HistogramData> GetSnapshotHistograms() {
    // Flatten what is known to see what has changed since the last time.
    DeltaRecordingHistogramSnapshotManager snapshot_manager;
    // "true" to the begin() includes histograms held in persistent storage.
    base::StatisticsRecorder::PrepareDeltas(true, base::Histogram::kNoFlags,
                                            base::Histogram::kNoFlags,
                                            &snapshot_manager);
    return snapshot_manager.GetRecordedDeltaHistograms();
  }

  void RegisterSubprocessAllocator(
      content::ChildProcessId id,
      std::unique_ptr<base::PersistentHistogramAllocator> allocator) {
    SubprocessMetricsProvider::GetInstance()->RegisterSubprocessAllocator(
        id, std::move(allocator));
  }

  class ScopedWebiumMetricsNameMapper {
   public:
    ScopedWebiumMetricsNameMapper(
        content::BrowserTaskEnvironment* task_environment,
        std::unique_ptr<MetricsNameMapper> mapper)
        : task_environment_(task_environment), mapper_(std::move(mapper)) {
      SubprocessMetricsProvider::GetInstance()
          ->webium_metrics_name_mapper_.swap(mapper_);
    }

    ScopedWebiumMetricsNameMapper(const ScopedWebiumMetricsNameMapper&) =
        delete;
    ScopedWebiumMetricsNameMapper& operator=(
        const ScopedWebiumMetricsNameMapper&) = delete;

    ~ScopedWebiumMetricsNameMapper() {
      task_environment_->RunUntilIdle();
      SubprocessMetricsProvider::GetInstance()
          ->webium_metrics_name_mapper_.swap(mapper_);
    }

   private:
    raw_ptr<content::BrowserTaskEnvironment> task_environment_;
    std::unique_ptr<MetricsNameMapper> mapper_;
  };

  void DeregisterSubprocessAllocator(content::ChildProcessId id) {
    SubprocessMetricsProvider::GetInstance()->DeregisterSubprocessAllocator(id);
  }

  void RecreateTaskRunnerForTesting() {
    SubprocessMetricsProvider::GetInstance()->RecreateTaskRunnerForTesting();
  }

  std::string_view GetHistogramNameForMerging(
      bool is_webium_renderer,
      const base::HistogramBase& histogram LIFETIME_BOUND) {
    return SubprocessMetricsProvider::GetHistogramNameForMerging(
        is_webium_renderer, histogram);
  }

  content::BrowserTaskEnvironment* task_environment() {
    return &task_environment_;
  }

 private:
  // A thread-bundle makes the tests appear on the UI thread, something that is
  // checked in methods called from the SubprocessMetricsProvider class under
  // test. This must be constructed before the |provider_| field.
  content::BrowserTaskEnvironment task_environment_;

  std::unique_ptr<base::StatisticsRecorder> test_recorder_;
};

TEST_F(SubprocessMetricsProviderTest, SnapshotMetrics) {
  base::HistogramBase* foo = base::Histogram::FactoryGet("_foo", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* bar = base::Histogram::FactoryGet("_bar", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* baz = base::Histogram::FactoryGet("_baz", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* foobar = base::SparseHistogram::FactoryGet(
      "_foobar", base::HistogramBase::kUmaTargetedHistogramFlag);
  foo->Add(42);
  bar->Add(84);
  foobar->Add(1);
  foobar->Add(2);
  foobar->Add(3);

  // Register a new allocator that duplicates the global one.
  base::GlobalHistogramAllocator* global_allocator(
      base::GlobalHistogramAllocator::ReleaseForTesting());
  auto duplicate_allocator = CreateDuplicateAllocator(global_allocator);
  bool duplicate_allocator_destroyed = false;
  duplicate_allocator->SetDestroyedCallback(base::BindLambdaForTesting(
      [&] { duplicate_allocator_destroyed = true; }));
  RegisterSubprocessAllocator(content::ChildProcessId(123),
                              std::move(duplicate_allocator));

  // Recording should find the two histograms created in persistent memory.
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/42},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/84},
                  HistogramData{"_foobar", /*total_count=*/3, /*sum=*/6}));

  // A second run should have nothing to produce.
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());

  // Create a new histogram and update existing ones. Should now report 3 items.
  baz->Add(1969);
  foo->Add(10);
  bar->Add(20);
  foobar->Add(4);
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/10},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/20},
                  HistogramData{"_baz", /*total_count=*/1, /*sum=*/1969},
                  HistogramData{"_foobar", /*total_count=*/1, /*sum=*/4}));

  // Ensure that deregistering does a final merge of the data.
  foo->Add(10);
  bar->Add(20);
  DeregisterSubprocessAllocator(content::ChildProcessId(123));
  // Do not call MergeHistogramDeltas() here, because the call to
  // DeregisterSubprocessAllocator() should have already scheduled a task to
  // merge the histograms.
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
  task_environment()->RunUntilIdle();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/10},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/20}));
  // The allocator should have been released after deregistering.
  EXPECT_TRUE(duplicate_allocator_destroyed);

  // Further snapshots should be empty even if things have changed.
  foo->Add(10);
  bar->Add(20);
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
}

TEST_F(SubprocessMetricsProviderTest, SnapshotMetricsAsync) {
  base::HistogramBase* foo = base::Histogram::FactoryGet("_foo", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* bar = base::Histogram::FactoryGet("_bar", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* baz = base::Histogram::FactoryGet("_baz", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* foobar = base::SparseHistogram::FactoryGet(
      "_foobar", base::HistogramBase::kUmaTargetedHistogramFlag);
  foo->Add(42);
  bar->Add(84);
  foobar->Add(1);
  foobar->Add(2);
  foobar->Add(3);

  // Register a new allocator that duplicates the global one.
  base::GlobalHistogramAllocator* global_allocator(
      base::GlobalHistogramAllocator::ReleaseForTesting());
  RegisterSubprocessAllocator(content::ChildProcessId(123),
                              CreateDuplicateAllocator(global_allocator));

  // Recording should find the two histograms created in persistent memory.
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting(
      /*async=*/true, /*done_callback=*/task_environment()->QuitClosure());
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
  task_environment()->RunUntilQuit();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/42},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/84},
                  HistogramData{"_foobar", /*total_count=*/3, /*sum=*/6}));

  // A second run should have nothing to produce.
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting(
      /*async=*/true, /*done_callback=*/task_environment()->QuitClosure());
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
  task_environment()->RunUntilQuit();
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());

  // Create a new histogram and update existing ones. Should now report 3 items.
  baz->Add(1969);
  foo->Add(10);
  bar->Add(20);
  foobar->Add(4);
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting(
      /*async=*/true, /*done_callback=*/task_environment()->QuitClosure());
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
  task_environment()->RunUntilQuit();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/10},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/20},
                  HistogramData{"_baz", /*total_count=*/1, /*sum=*/1969},
                  HistogramData{"_foobar", /*total_count=*/1, /*sum=*/4}));

  // Ensure that deregistering does a final merge of the data.
  foo->Add(10);
  bar->Add(20);
  DeregisterSubprocessAllocator(content::ChildProcessId(123));
  // Do not call MergeHistogramDeltas() here, because the call to
  // DeregisterSubprocessAllocator() should have already scheduled a task to
  // merge the histograms.
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
  task_environment()->RunUntilIdle();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/10},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/20}));

  // Further snapshots should be empty even if things have changed.
  foo->Add(10);
  bar->Add(20);
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting(
      /*async=*/true, /*done_callback=*/task_environment()->QuitClosure());
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
  task_environment()->RunUntilQuit();
  EXPECT_THAT(GetSnapshotHistograms(), IsEmpty());
}

// Verifies that it is fine to deregister an allocator even if background tasks
// that access it are still pending/running.
TEST_F(SubprocessMetricsProviderTest, AllocatorRefCounted) {
  base::HistogramBase* foo = base::Histogram::FactoryGet("_foo", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* bar = base::Histogram::FactoryGet("_bar", 1, 100, 10,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* baz = base::SparseHistogram::FactoryGet(
      "_baz", base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* foobar = base::SparseHistogram::FactoryGet(
      "_foobar", base::HistogramBase::kUmaTargetedHistogramFlag);
  foo->Add(42);
  bar->Add(84);
  baz->Add(1);
  baz->Add(2);
  baz->Add(3);
  foobar->Add(4);
  foobar->Add(5);
  foobar->Add(6);

  // Register a new allocator that duplicates the global one.
  base::GlobalHistogramAllocator* global_allocator(
      base::GlobalHistogramAllocator::ReleaseForTesting());
  auto duplicate_allocator = CreateDuplicateAllocator(global_allocator);
  bool duplicate_allocator_destroyed = false;
  duplicate_allocator->SetDestroyedCallback(base::BindLambdaForTesting(
      [&] { duplicate_allocator_destroyed = true; }));
  RegisterSubprocessAllocator(content::ChildProcessId(123),
                              std::move(duplicate_allocator));

  // Merge histogram deltas. This will be done asynchronously.
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting(
      /*async=*/true, /*done_callback=*/base::DoNothing());
  // Deregister the allocator. This will be done asynchronously.
  DeregisterSubprocessAllocator(content::ChildProcessId(123));

  // The call to DeregisterSubprocessAllocator() above will have removed the
  // allocator from the internal map. However, the allocator should not have
  // been freed yet as there are still background tasks pending/running
  // that have a reference to it (i.e., the tasks from MergeHistogramDeltas()
  // and DeregisterSubprocessAllocator()).
  ASSERT_FALSE(duplicate_allocator_destroyed);

  // Run tasks.
  task_environment()->RunUntilIdle();

  // After all the tasks have finished, the allocator should have been released.
  EXPECT_TRUE(duplicate_allocator_destroyed);

  // Verify that the histograms were merged.
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{"_foo", /*total_count=*/1, /*sum=*/42},
                  HistogramData{"_bar", /*total_count=*/1, /*sum=*/84},
                  HistogramData{"_baz", /*total_count=*/3, /*sum=*/6},
                  HistogramData{"_foobar", /*total_count=*/3, /*sum=*/15}));
}

TEST_F(SubprocessMetricsProviderTest, WebiumRendererExemptFromNameMapping) {
  MetricsNameMappingConfiguration config;
  auto* rule = config.add_rules();
  rule->set_metric_name("_flagged_ruled");
  rule->set_new_metric_name("_renamed_flagged");
  rule = config.add_rules();
  rule->set_metric_name("_unflagged_ruled");
  rule->set_new_metric_name("_renamed");

  ScopedWebiumMetricsNameMapper scoped_mapper(
      task_environment(), std::make_unique<MetricsNameMapper>(
                              base::Base64Encode(config.SerializeAsString())));

  constexpr int32_t kUma = base::HistogramBase::kUmaTargetedHistogramFlag;
  constexpr int32_t kExempt =
      kUma | base::HistogramBase::kExemptFromNameMappingFlag;
  base::Histogram::FactoryGet("_flagged", 1, 100, 10, kExempt)->Add(1);
  base::Histogram::FactoryGet("_flagged_ruled", 1, 100, 10, kExempt)->Add(2);
  base::SparseHistogram::FactoryGet("_flagged_sparse", kExempt)->Add(5);
  base::Histogram::FactoryGet("_unflagged_ruled", 1, 100, 10, kUma)->Add(3);
  base::Histogram::FactoryGet("_unflagged_dropped", 1, 100, 10, kUma)->Add(4);

  SubprocessMetricsProvider::GetInstance()->RegisterSubprocessAllocator(
      content::ChildProcessId(123),
      CreateDuplicateAllocator(
          base::GlobalHistogramAllocator::ReleaseForTesting()),
      /*is_webium_renderer=*/true);
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(HistogramData{"_flagged", 1, 1},
                                   HistogramData{"_renamed_flagged", 1, 2},
                                   HistogramData{"_flagged_sparse", 1, 5},
                                   HistogramData{"_renamed", 1, 3}));
  DeregisterSubprocessAllocator(content::ChildProcessId(123));
  for (const char* name : {"_flagged", "_renamed_flagged", "_flagged_sparse"}) {
    base::HistogramBase* merged = base::StatisticsRecorder::FindHistogram(name);
    ASSERT_TRUE(merged) << name;
    EXPECT_FALSE(
        merged->HasFlags(base::HistogramBase::kExemptFromNameMappingFlag));
  }
}

TEST_F(SubprocessMetricsProviderTest,
       WebiumRendererMutatedNameAfterGetHistogramCannotBypassAllowlist) {
  constexpr std::string_view kAllowedName = "_allowed_metric";
  constexpr std::string_view kBlockedName = "_blocked_metric";
  static_assert(kAllowedName.size() == kBlockedName.size());

  MetricsNameMappingConfiguration config;
  config.add_rules()->set_metric_name(std::string(kAllowedName));

  ScopedWebiumMetricsNameMapper scoped_mapper(
      task_environment(), std::make_unique<MetricsNameMapper>(
                              base::Base64Encode(config.SerializeAsString())));

  base::Histogram::FactoryGet(kAllowedName, 1, 100, 10,
                              base::HistogramBase::kUmaTargetedHistogramFlag)
      ->Add(42);

  base::GlobalHistogramAllocator* global_allocator =
      base::GlobalHistogramAllocator::ReleaseForTesting();
  auto duplicate_allocator = CreateDuplicateAllocator(global_allocator);

  using PersistentHistogramData =
      base::PersistentHistogramAllocator::PersistentHistogramData;
  base::PersistentMemoryAllocator::Reference ref = 0;
  std::unique_ptr<base::HistogramBase> recovered;
  base::PersistentMemoryAllocator::Iterator mem_iter(
      duplicate_allocator->memory_allocator());
  while (base::PersistentMemoryAllocator::Reference candidate =
             mem_iter.GetNextOfType<PersistentHistogramData>()) {
    std::unique_ptr<base::HistogramBase> histogram =
        duplicate_allocator->GetHistogram(candidate);
    if (histogram && histogram->histogram_name() == kAllowedName) {
      ref = candidate;
      recovered = std::move(histogram);
      break;
    }
  }
  ASSERT_NE(0u, ref);
  ASSERT_TRUE(recovered);
  EXPECT_EQ(kAllowedName, recovered->histogram_name());

  // Resolve the allowed name BEFORE mutating shared memory to exercise the
  // TOCTOU window between allowlist evaluation and merging.
  std::string_view final_name =
      GetHistogramNameForMerging(/*is_webium_renderer=*/true, *recovered);
  ASSERT_EQ(kAllowedName, final_name);

  // Simulate a compromised renderer overwriting the histogram name in shared
  // memory in-place after GetHistogram() and GetHistogramNameForMerging().
  size_t alloc_size = 0;
  PersistentHistogramData* data =
      duplicate_allocator->memory_allocator()
          ->GetAsObject<PersistentHistogramData>(ref, &alloc_size);
  ASSERT_TRUE(data);
  // SAFETY: `GetAsObject()` guarantees `data` points to an allocation of at
  // least `alloc_size` valid bytes.
  base::span<char> name_area =
      UNSAFE_BUFFERS(base::span(reinterpret_cast<char*>(data), alloc_size))
          .subspan<offsetof(PersistentHistogramData, name)>();
  ASSERT_GT(name_area.size(), kBlockedName.size());
  name_area.copy_prefix_from(kBlockedName);
  name_area[kBlockedName.size()] = '\0';

  EXPECT_EQ(kAllowedName, final_name);
  EXPECT_EQ(kAllowedName, recovered->histogram_name());
  EXPECT_EQ(base::PersistentHistogramAllocator::MergeResult::kSuccess,
            duplicate_allocator->MergeHistogramDeltaToStatisticsRecorder(
                recovered.get(), final_name));

  EXPECT_THAT(GetSnapshotHistograms(),
              UnorderedElementsAre(
                  HistogramData{kAllowedName, /*count=*/1, /*sum=*/42}));
  EXPECT_EQ(nullptr, base::StatisticsRecorder::FindHistogram(kBlockedName));
  EXPECT_NE(nullptr, base::StatisticsRecorder::FindHistogram(kAllowedName));
}

TEST_F(SubprocessMetricsProviderTest, MergeSkipsEmptyMetadata) {
  base::HistogramBase* foo = base::Histogram::FactoryGet(
      "_foo", 1, 100, 10, base::HistogramBase::kUmaTargetedHistogramFlag);
  base::HistogramBase* bar = base::Histogram::FactoryGet(
      "_bar", 1, 100, 10, base::HistogramBase::kUmaTargetedHistogramFlag);
  // Record two distinct buckets on `_foo` so it transitions to multi-bucket
  // mode (`single_sample` disabled).
  foo->Add(1);
  foo->Add(50);
  bar->Add(20);

  base::GlobalHistogramAllocator* global_allocator =
      base::GlobalHistogramAllocator::ReleaseForTesting();
  auto duplicate_allocator = CreateDuplicateAllocator(global_allocator);

  using PersistentHistogramData =
      base::PersistentHistogramAllocator::PersistentHistogramData;
  PersistentHistogramData* foo_data = nullptr;
  {
    base::PersistentMemoryAllocator::Iterator mem_iter(
        duplicate_allocator->memory_allocator());
    while (base::PersistentMemoryAllocator::Reference ref =
               mem_iter.GetNextOfType<PersistentHistogramData>()) {
      std::unique_ptr<base::HistogramBase> h =
          duplicate_allocator->GetHistogram(ref);
      if (h && h->histogram_name() == "_foo") {
        foo_data = duplicate_allocator->memory_allocator()
                       ->GetAsObject<PersistentHistogramData>(ref);
        break;
      }
    }
  }
  ASSERT_TRUE(foo_data);

  RegisterSubprocessAllocator(content::ChildProcessId(123),
                              std::move(duplicate_allocator));

  // Initial periodic merge drains both histograms, leaving `_foo` in
  // multi-bucket mode with `single_sample` disabled and `redundant_count == 0`.
  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(
      GetSnapshotHistograms(),
      UnorderedElementsAre(HistogramData{"_foo", /*count=*/2, /*sum=*/51},
                           HistogramData{"_bar", /*count=*/1, /*sum=*/20}));
  ASSERT_TRUE(foo_data->samples_metadata.single_sample.IsDisabled());
  ASSERT_EQ(0, base::subtle::NoBarrier_Load(
                   &foo_data->samples_metadata.redundant_count));

  base::HistogramBase* merged_foo =
      base::StatisticsRecorder::FindHistogram("_foo");
  ASSERT_TRUE(merged_foo);
  ASSERT_EQ(0, merged_foo->SnapshotSamples()->GetCount(80));

  // Record a new sample on both histograms, then zero `_foo`'s
  // `redundant_count` to verify that `MergeHistogramDeltasFromAllocator()`
  // checks unlogged metadata via `GetNextWithUnloggedSamples()` and skips
  // `_foo` without reading its buckets.
  foo->Add(80);
  bar->Add(40);
  base::subtle::NoBarrier_Store(&foo_data->samples_metadata.redundant_count, 0);

  SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  EXPECT_THAT(GetSnapshotHistograms(), UnorderedElementsAre(HistogramData{
                                           "_bar", /*count=*/1, /*sum=*/40}));
  EXPECT_EQ(0, merged_foo->SnapshotSamples()->GetCount(80));
  EXPECT_EQ(2, merged_foo->SnapshotSamples()->TotalCount());

  // Deregistering the subprocess runs the final exit merge via `GetNext()`,
  // which visits all records and recovers `_foo`'s stranded bucket sample
  // (`80`) even with `redundant_count == 0`, alongside `_bar`'s fresh sample.
  bar->Add(60);
  DeregisterSubprocessAllocator(content::ChildProcessId(123));
  task_environment()->RunUntilIdle();
  EXPECT_THAT(
      GetSnapshotHistograms(),
      UnorderedElementsAre(HistogramData{"_foo", /*count=*/1, /*sum=*/80},
                           HistogramData{"_bar", /*count=*/1, /*sum=*/60}));
  EXPECT_EQ(1, merged_foo->SnapshotSamples()->GetCount(80));
  EXPECT_EQ(3, merged_foo->SnapshotSamples()->TotalCount());
}

}  // namespace metrics
