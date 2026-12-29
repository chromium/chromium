// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/system_memory_list_metrics_provider_win.h"

#include <windows.h>

#include <ntstatus.h>

#include <limits>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/flat_set.h"
#include "base/metrics/metrics_hashes.h"
#include "base/profiler/metadata_recorder.h"
#include "base/profiler/sample_metadata.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_amount_of_physical_memory_override.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/metrics_proto/chrome_user_metrics_extension.pb.h"

namespace {
constexpr char kZeroMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.ExhaustedIntervalsPerThirtySeconds.ZeroList";
constexpr char kFreeMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.ExhaustedIntervalsPerThirtySeconds.FreeList";
constexpr char kStandbyMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.ExhaustedIntervalsPerThirtySeconds.StandbyList";
constexpr char kAllMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.ExhaustedIntervalsPerThirtySeconds."
    "AllLists";
constexpr char kLowZeroMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.LowIntervalsPerThirtySeconds.ZeroList";
constexpr char kLowFreeMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.LowIntervalsPerThirtySeconds.FreeList";
constexpr char kLowStandbyMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.LowIntervalsPerThirtySeconds.StandbyList";
constexpr char kLowAllMemoryListHistogramName[] =
    "Memory.SystemMemoryLists.LowIntervalsPerThirtySeconds."
    "AllLists";
constexpr char kIntervalsBelow150MBHistogramName[] =
    "Memory.SystemMemoryLists.IntervalsBelow150MB";
constexpr char kIntervalsBelow250MBHistogramName[] =
    "Memory.SystemMemoryLists.IntervalsBelow250MB";
constexpr char kIntervalsBelow350MBHistogramName[] =
    "Memory.SystemMemoryLists.IntervalsBelow350MB";
constexpr char kIntervalsBelow5PctHistogramName[] =
    "Memory.SystemMemoryLists.IntervalsBelow5Pct";
constexpr char kIntervalsBelow10PctHistogramName[] =
    "Memory.SystemMemoryLists.IntervalsBelow10Pct";
constexpr char kIntervalsBelow15PctHistogramName[] =
    "Memory.SystemMemoryLists.IntervalsBelow15Pct";
constexpr char kTotalIntervalsRecordedHistogramName[] =
    "Memory.SystemMemoryLists.TotalIntervalsRecorded";
constexpr char kFreeListCountHistogramName[] =
    "Memory.SystemMemoryLists.FreePageCount";
constexpr char kZeroListCountHistogramName[] =
    "Memory.SystemMemoryLists.ZeroPageCount";
constexpr char kModifiedListCountHistogramName[] =
    "Memory.SystemMemoryLists.ModifiedPageCount";
constexpr char kMaxModifiedListCountHistogramName[] =
    "Memory.SystemMemoryLists.MaxModifiedPageCount";
constexpr char kMinAvailableMemoryMBHistogramName[] =
    "Memory.SystemMemoryLists.MinAvailableMemoryMB";
constexpr char kMinAvailableMemoryPercentHistogramName[] =
    "Memory.SystemMemoryLists.MinAvailableMemoryPercent";
constexpr char kMaxAvailableMemoryAfterMinMBHistogramName[] =
    "Memory.SystemMemoryLists.MaxAvailableMemoryAfterMinMB";
constexpr char kMaxAvailableMemoryAfterMinPercentHistogramName[] =
    "Memory.SystemMemoryLists.MaxAvailableMemoryAfterMinPercent";
constexpr char kStandbyListCountHistogramName[] =
    "Memory.SystemMemoryLists.StandbyPageCount";
constexpr char kPerRecordMinAvailableMemoryMBHistogramName[] =
    "Memory.SystemMemoryLists.PerRecord.MinAvailableMemoryMB";
constexpr char kPerRecordMinAvailableMemoryPercentHistogramName[] =
    "Memory.SystemMemoryLists.PerRecord.MinAvailableMemoryPercent";
constexpr char kPerRecordMaxAvailableMemoryAfterMinMBHistogramName[] =
    "Memory.SystemMemoryLists.PerRecord.MaxAvailableMemoryAfterMinMB";
constexpr char kPerRecordMaxAvailableMemoryAfterMinPercentHistogramName[] =
    "Memory.SystemMemoryLists.PerRecord.MaxAvailableMemoryAfterMinPercent";

// Duration of recording windows in tests that use
// ReportAvailableMiBAndEndWindow().
constexpr base::TimeDelta kTestRecordingInterval = base::Milliseconds(500);

// Returns a getter action that reports `available_mib` MiB of Available
// memory.
auto ReportAvailableMiB(uintptr_t available_mib) {
  return [available_mib](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
    info = SYSTEM_MEMORY_LIST_INFORMATION{0};
    info.FreePageCount = available_mib * 256;
    return STATUS_SUCCESS;
  };
}

// Same as ReportAvailableMiB(), but sleeps for `kTestRecordingInterval` first
// so that the current recording window ends on this sample.
auto ReportAvailableMiBAndEndWindow(uintptr_t available_mib) {
  return [available_mib](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
    base::PlatformThread::Sleep(kTestRecordingInterval);
    return ReportAvailableMiB(available_mib)(info);
  };
}

constexpr char kStandbyListByPriorityCatString[] =
    "Memory.SystemMemoryLists.StandbyPageCountByPriority.";

class MemoryListInfoGetter {
 public:
  virtual NTSTATUS Get(SYSTEM_MEMORY_LIST_INFORMATION& info) = 0;
};
}  // namespace

class TestSystemMemoryListMetricsProvider
    : public SystemMemoryListMetricsProvider {
 public:
  TestSystemMemoryListMetricsProvider(base::TimeDelta sampling_interval,
                                      base::TimeDelta recording_interval,
                                      MemoryListInfoGetter& getter)
      : SystemMemoryListMetricsProvider(sampling_interval, recording_interval),
        getter_(getter) {}

  // Makes the provider sample the n-th window that ends after the last
  // ProvideCurrentSessionData() call if n is in `window_numbers`, instead of
  // picking windows at random.
  void SetSampledWindowNumbers(base::flat_set<int> window_numbers) {
    sampled_window_numbers_ = std::move(window_numbers);
  }

  // Window numbers passed to ShouldSampleEndedWindow(). Read only while the
  // sampling thread is stopped.
  const std::vector<int>& ended_window_numbers() const {
    return ended_window_numbers_;
  }

 private:
  NTSTATUS GetSystemMemoryListInformation(
      SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) override {
    return getter_->Get(memory_list_info);
  }

  bool ShouldSampleEndedWindow(int window_number) override {
    ended_window_numbers_.push_back(window_number);
    return sampled_window_numbers_.contains(window_number);
  }

  const base::raw_ref<MemoryListInfoGetter> getter_;
  base::flat_set<int> sampled_window_numbers_;
  std::vector<int> ended_window_numbers_;
};

class MockMemoryListInfoGetter : public MemoryListInfoGetter {
 public:
  MOCK_METHOD(NTSTATUS, Get, (SYSTEM_MEMORY_LIST_INFORMATION&), (override));
};

class WinSystemMemoryListMetricsProviderTest : public testing::Test {
 protected:
  base::test::TaskEnvironment environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  MockMemoryListInfoGetter getter_;
  base::RunLoop run_loop_;
  base::HistogramTester histogram_tester_;
  metrics::ChromeUserMetricsExtension uma_proto_;
};

// Verifies that we correctly set an empty memory list as exhausted.
TEST_F(WinSystemMemoryListMetricsProviderTest, SystemListEmpty) {
  EXPECT_CALL(getter_, Get(testing::_))
      .WillOnce(
          [](SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            memory_list_info = SYSTEM_MEMORY_LIST_INFORMATION{0};
            return STATUS_SUCCESS;
          })
      .WillOnce(
          [](SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            memory_list_info = SYSTEM_MEMORY_LIST_INFORMATION{0};
            return STATUS_SUCCESS;
          })
      .WillOnce(
          [quit_closure = run_loop_.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(100),
                                              base::Milliseconds(50), getter_);

  sampler.OnRecordingEnabled();

  run_loop_.Run();

  histogram_tester_.ExpectTotalCount(kZeroMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kZeroMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kFreeMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kFreeMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kStandbyMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kStandbyMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kAllMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kAllMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kLowZeroMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kLowZeroMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kLowFreeMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kLowFreeMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kLowStandbyMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kLowStandbyMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kLowAllMemoryListHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kLowAllMemoryListHistogramName, 1, 1);

  histogram_tester_.ExpectTotalCount(kTotalIntervalsRecordedHistogramName, 2);
  histogram_tester_.ExpectBucketCount(kTotalIntervalsRecordedHistogramName, 1,
                                      2);

  histogram_tester_.ExpectUniqueSample(kFreeListCountHistogramName, 0, 2);
  histogram_tester_.ExpectUniqueSample(kZeroListCountHistogramName, 0, 2);
  histogram_tester_.ExpectUniqueSample(kStandbyListCountHistogramName, 0, 2);
  for (int priority_number = 1; priority_number <= 8; ++priority_number) {
    histogram_tester_.ExpectUniqueSample(
        base::StrCat({kStandbyListByPriorityCatString,
                      base::NumberToString(priority_number)}),
        0, 2);
  }
  histogram_tester_.ExpectUniqueSample(kModifiedListCountHistogramName, 0, 2);
}

// Verifies that we correctly set a non-empty memory list as non-exhausted.
TEST_F(WinSystemMemoryListMetricsProviderTest, SystemListFull) {
  EXPECT_CALL(getter_, Get(testing::_))
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info)
                    -> NTSTATUS {
        memory_list_info = SYSTEM_MEMORY_LIST_INFORMATION{
            1, 1, 1, 1, 1, {1, 1, 1, 1, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 1, 1, 1},
            1};
        return STATUS_SUCCESS;
      })
      .WillOnce(
          [quit_closure = run_loop_.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(100),
                                              base::Milliseconds(50), getter_);

  sampler.OnRecordingEnabled();

  run_loop_.Run();

  histogram_tester_.ExpectTotalCount(kZeroMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kZeroMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kFreeMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kFreeMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kStandbyMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kStandbyMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kAllMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kAllMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kLowZeroMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kLowZeroMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kLowFreeMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kLowFreeMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kLowStandbyMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kLowStandbyMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kLowAllMemoryListHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kLowAllMemoryListHistogramName, 0, 1);

  histogram_tester_.ExpectTotalCount(kTotalIntervalsRecordedHistogramName, 1);
  histogram_tester_.ExpectBucketCount(kTotalIntervalsRecordedHistogramName, 1,
                                      1);

  histogram_tester_.ExpectUniqueSample(kFreeListCountHistogramName, 1, 1);
  histogram_tester_.ExpectUniqueSample(kZeroListCountHistogramName, 1, 1);
  histogram_tester_.ExpectUniqueSample(kStandbyListCountHistogramName, 7, 1);
  for (int priority_number = 1; priority_number <= 8; ++priority_number) {
    histogram_tester_.ExpectUniqueSample(
        base::StrCat({kStandbyListByPriorityCatString,
                      base::NumberToString(priority_number)}),
        1, 1);
  }
  histogram_tester_.ExpectUniqueSample(kModifiedListCountHistogramName, 1, 1);
}

// Verifies that we correctly reset all the counters by ensuring we don't record
// '2' for any of the values.
TEST_F(WinSystemMemoryListMetricsProviderTest, SystemListCounterReset) {
  auto success_closure =
      [](SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
    memory_list_info = SYSTEM_MEMORY_LIST_INFORMATION{0};
    return STATUS_SUCCESS;
  };
  EXPECT_CALL(getter_, Get(testing::_))
      .WillOnce(success_closure)
      .WillOnce(success_closure)
      .WillOnce(
          [quit_closure = run_loop_.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(100),
                                              base::Milliseconds(50), getter_);

  sampler.OnRecordingEnabled();

  run_loop_.Run();

  histogram_tester_.ExpectBucketCount(kZeroMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kFreeMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kStandbyMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kAllMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kLowZeroMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kLowFreeMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kLowStandbyMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectBucketCount(kLowAllMemoryListHistogramName, 1, 1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow150MBHistogramName, 1, 2);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow250MBHistogramName, 1, 2);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow350MBHistogramName, 1, 2);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow5PctHistogramName, 1, 2);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow10PctHistogramName, 1, 2);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow15PctHistogramName, 1, 2);
  histogram_tester_.ExpectUniqueSample(kTotalIntervalsRecordedHistogramName, 1,
                                       2);
  histogram_tester_.ExpectUniqueSample(kFreeListCountHistogramName, 0, 2);
  histogram_tester_.ExpectUniqueSample(kZeroListCountHistogramName, 0, 2);
  histogram_tester_.ExpectUniqueSample(kStandbyListCountHistogramName, 0, 2);
  for (int priority_number = 1; priority_number <= 8; ++priority_number) {
    histogram_tester_.ExpectUniqueSample(
        base::StrCat({kStandbyListByPriorityCatString,
                      base::NumberToString(priority_number)}),
        0, 2);
  }

  histogram_tester_.ExpectUniqueSample(kModifiedListCountHistogramName, 0, 2);
}

TEST_F(WinSystemMemoryListMetricsProviderTest, SampleMetadataSetDuringRuns) {
  base::MetadataRecorder::ItemArray items;
  size_t initial_item_count =
      base::MetadataRecorder::MetadataProvider(
          base::GetSampleMetadataRecorder(), base::PlatformThread::CurrentId())
          .GetItems(&items);

  auto success_closure =
      [](SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
    memory_list_info = SYSTEM_MEMORY_LIST_INFORMATION{0};
    return STATUS_SUCCESS;
  };
  EXPECT_CALL(getter_, Get(testing::_))
      .WillOnce(success_closure)
      .WillOnce(
          [&](SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            EXPECT_EQ(initial_item_count + 2,
                      base::MetadataRecorder::MetadataProvider(
                          base::GetSampleMetadataRecorder(),
                          base::PlatformThread::CurrentId())
                          .GetItems(&items));
            EXPECT_EQ(base::HashMetricName("WindowsZeroPageCount"),
                      items[initial_item_count].name_hash);
            EXPECT_FALSE(items[initial_item_count].key.has_value());
            EXPECT_EQ(0, items[initial_item_count].value);
            run_loop_.Quit();
            return STATUS_ACCESS_DENIED;
          });

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(100),
                                              base::Milliseconds(50), getter_);

  sampler.OnRecordingEnabled();
  run_loop_.Run();
}

// Verifies 30-second extrema and low-Available interval counters across
// multiple sampling ticks.
TEST_F(WinSystemMemoryListMetricsProviderTest,
       ExtremaAndIntervalsBelowThresholds) {
  base::test::ScopedAmountOfPhysicalMemoryOverride physical_memory_override(
      base::GiB(16));
  constexpr uintptr_t kPagesPerMiB = 256;

  EXPECT_CALL(getter_, Get(testing::_))
      // Tick 1 (pre-trough peak): Available = 3200 MiB (19%), Modified = 900
      // MiB.
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.FreePageCount = 3200 * kPagesPerMiB;
        info.ModifiedPageCount = 900 * kPagesPerMiB;
        return STATUS_SUCCESS;
      })
      // Tick 2: Available = 200 MiB (1%), Modified = 920 MiB.
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.FreePageCount = 200 * kPagesPerMiB;
        info.ModifiedPageCount = 920 * kPagesPerMiB;
        return STATUS_SUCCESS;
      })
      // Tick 3 (Available trough & Modified peak): Available = 100 MiB (0%),
      // Modified = 960 MiB (5%).
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.FreePageCount = 100 * kPagesPerMiB;
        info.ModifiedPageCount = 960 * kPagesPerMiB;
        return STATUS_SUCCESS;
      })
      // Tick 4: Available = 600 MiB (3%), Modified = 300 MiB.
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.PageCountByPriority[5] = 600 * kPagesPerMiB;
        info.ModifiedPageCount = 300 * kPagesPerMiB;
        return STATUS_SUCCESS;
      })
      // Tick 5 (post-trough peak): Available = 2400 MiB (14%), Modified = 64
      // MiB.
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.PageCountByPriority[5] = 2400 * kPagesPerMiB;
        info.ModifiedPageCount = 64 * kPagesPerMiB;
        return STATUS_SUCCESS;
      })
      // Tick 6: Available = 1200 MiB (7%), Modified = 65 MiB. Sleep so that the
      // 30s window closes on this tick regardless of timer resolution.
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        base::PlatformThread::Sleep(base::Milliseconds(500));
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.PageCountByPriority[5] = 1200 * kPagesPerMiB;
        info.ModifiedPageCount = 65 * kPagesPerMiB;
        return STATUS_SUCCESS;
      })
      .WillOnce(
          [quit_closure = run_loop_.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(1),
                                              base::Milliseconds(500), getter_);

  sampler.OnRecordingEnabled();
  run_loop_.Run();

  histogram_tester_.ExpectUniqueSample(kTotalIntervalsRecordedHistogramName, 6,
                                       1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow150MBHistogramName, 1, 1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow250MBHistogramName, 2, 1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow350MBHistogramName, 2, 1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow5PctHistogramName, 3, 1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow10PctHistogramName, 4, 1);
  histogram_tester_.ExpectUniqueSample(kIntervalsBelow15PctHistogramName, 5, 1);

  histogram_tester_.ExpectUniqueSample(kMinAvailableMemoryMBHistogramName, 100,
                                       1);
  histogram_tester_.ExpectUniqueSample(kMinAvailableMemoryPercentHistogramName,
                                       0, 1);
  // Expect the peak after the trough (2400 MiB / 14%), not the pre-trough peak
  // (3200 MiB / 19%) or the end-of-window value (1200 MiB / 7%).
  histogram_tester_.ExpectUniqueSample(
      kMaxAvailableMemoryAfterMinMBHistogramName, 2400, 1);
  histogram_tester_.ExpectUniqueSample(
      kMaxAvailableMemoryAfterMinPercentHistogramName, 14, 1);
  histogram_tester_.ExpectUniqueSample(kModifiedListCountHistogramName,
                                       65 * kPagesPerMiB, 1);
  histogram_tester_.ExpectUniqueSample(kMaxModifiedListCountHistogramName,
                                       960 * kPagesPerMiB, 1);
}

// Verifies that the per-record histograms are emitted only from
// ProvideCurrentSessionData(), with the extremes of the sampled recording
// window, and only once for the windows that ended since the previous call.
TEST_F(WinSystemMemoryListMetricsProviderTest,
       PerRecordHistogramsEmitSampledWindowOnce) {
  base::test::ScopedAmountOfPhysicalMemoryOverride physical_memory_override(
      base::GiB(16));

  EXPECT_CALL(getter_, Get(testing::_))
      // Window 1: min = 100 MiB, max after min = 2400 MiB.
      .WillOnce(ReportAvailableMiB(3200))
      .WillOnce(ReportAvailableMiB(100))
      .WillOnce(ReportAvailableMiB(2400))
      .WillOnce(ReportAvailableMiBAndEndWindow(1200))
      // Window 2: min = 200 MiB (1%), max after min = 3000 MiB (18%). The
      // pre-trough peak (4000 MiB) is ignored.
      .WillOnce(ReportAvailableMiB(4000))
      .WillOnce(ReportAvailableMiB(200))
      .WillOnce(ReportAvailableMiB(3000))
      .WillOnce(ReportAvailableMiBAndEndWindow(1000))
      // Window 3: min = 500 MiB, max after min = 700 MiB.
      .WillOnce(ReportAvailableMiB(500))
      .WillOnce(ReportAvailableMiBAndEndWindow(700))
      .WillOnce(
          [quit_closure = run_loop_.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(1),
                                              kTestRecordingInterval, getter_);
  // Window 2 replaces window 1, and window 3 does not replace window 2.
  sampler.SetSampledWindowNumbers({1, 2});
  sampler.OnRecordingEnabled();
  run_loop_.Run();
  sampler.OnRecordingDisabled();
  EXPECT_THAT(sampler.ended_window_numbers(), testing::ElementsAre(1, 2, 3));

  // The 30-second histograms hold one sample per window, which can't be paired
  // within a record.
  histogram_tester_.ExpectTotalCount(kMinAvailableMemoryMBHistogramName, 3);
  histogram_tester_.ExpectTotalCount(kMaxAvailableMemoryAfterMinMBHistogramName,
                                     3);
  // Nothing is emitted per record until ProvideCurrentSessionData().
  histogram_tester_.ExpectTotalCount(
      kPerRecordMinAvailableMemoryMBHistogramName, 0);

  sampler.ProvideCurrentSessionData(&uma_proto_);
  histogram_tester_.ExpectUniqueSample(
      kPerRecordMinAvailableMemoryMBHistogramName, 200, 1);
  histogram_tester_.ExpectUniqueSample(
      kPerRecordMaxAvailableMemoryAfterMinMBHistogramName, 3000, 1);
  histogram_tester_.ExpectUniqueSample(
      kPerRecordMinAvailableMemoryPercentHistogramName, 1, 1);
  histogram_tester_.ExpectUniqueSample(
      kPerRecordMaxAvailableMemoryAfterMinPercentHistogramName, 18, 1);

  // No window ended since the previous call: nothing is emitted.
  sampler.ProvideCurrentSessionData(&uma_proto_);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMinAvailableMemoryMBHistogramName, 1);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMaxAvailableMemoryAfterMinMBHistogramName, 1);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMinAvailableMemoryPercentHistogramName, 1);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMaxAvailableMemoryAfterMinPercentHistogramName, 1);
}

// Verifies that each record only reports windows that ended during that
// record, that window numbers restart at 1 in each record, and that windows
// that ended before OnRecordingDisabled(), which precedes the closing of the
// last record at shutdown, are reported.
TEST_F(WinSystemMemoryListMetricsProviderTest,
       PerRecordHistogramsResetBetweenRecords) {
  base::RunLoop first_record_run_loop;
  base::RunLoop second_record_run_loop;
  base::WaitableEvent first_record_closed;

  EXPECT_CALL(getter_, Get(testing::_))
      // Record 1, window A: min = 500 MiB, max after min = 800 MiB.
      .WillOnce(ReportAvailableMiB(500))
      .WillOnce(ReportAvailableMiBAndEndWindow(800))
      // Wait until record 1 is closed. If this wait ends a window by itself,
      // record 2 has two windows and the last one is sampled.
      .WillOnce([quit_closure = first_record_run_loop.QuitClosure(),
                 &first_record_closed](
                    SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        quit_closure.Run();
        first_record_closed.Wait();
        return ReportAvailableMiB(8000)(info);
      })
      // Record 2, last window: min = 300 MiB, max after min = 600 MiB.
      .WillOnce(ReportAvailableMiB(300))
      .WillOnce(ReportAvailableMiBAndEndWindow(600))
      .WillOnce(
          [quit_closure = second_record_run_loop.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(1),
                                              kTestRecordingInterval, getter_);
  // Sample the last window of each record.
  sampler.SetSampledWindowNumbers({1, 2});
  sampler.OnRecordingEnabled();

  first_record_run_loop.Run();
  sampler.ProvideCurrentSessionData(&uma_proto_);
  histogram_tester_.ExpectUniqueSample(
      kPerRecordMinAvailableMemoryMBHistogramName, 500, 1);
  histogram_tester_.ExpectUniqueSample(
      kPerRecordMaxAvailableMemoryAfterMinMBHistogramName, 800, 1);
  first_record_closed.Signal();

  second_record_run_loop.Run();
  sampler.OnRecordingDisabled();
  sampler.ProvideCurrentSessionData(&uma_proto_);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMinAvailableMemoryMBHistogramName, 2);
  histogram_tester_.ExpectBucketCount(
      kPerRecordMinAvailableMemoryMBHistogramName, 300, 1);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMaxAvailableMemoryAfterMinMBHistogramName, 2);
  histogram_tester_.ExpectBucketCount(
      kPerRecordMaxAvailableMemoryAfterMinMBHistogramName, 600, 1);

  // The first window of record 2 is window number 1 again.
  ASSERT_GE(sampler.ended_window_numbers().size(), 2u);
  EXPECT_EQ(1, sampler.ended_window_numbers()[0]);
  EXPECT_EQ(1, sampler.ended_window_numbers()[1]);
}

// Verifies that nothing is emitted per record when no recording window ended.
TEST_F(WinSystemMemoryListMetricsProviderTest,
       PerRecordHistogramsNotEmittedWithoutEndedWindow) {
  EXPECT_CALL(getter_, Get(testing::_))
      .WillOnce(ReportAvailableMiB(100))
      .WillOnce(ReportAvailableMiB(200))
      .WillOnce(
          [quit_closure = run_loop_.QuitClosure()](
              SYSTEM_MEMORY_LIST_INFORMATION& memory_list_info) -> NTSTATUS {
            quit_closure.Run();
            return STATUS_ACCESS_DENIED;
          })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(1),
                                              base::Hours(1), getter_);
  sampler.ProvideCurrentSessionData(&uma_proto_);
  sampler.OnRecordingEnabled();
  run_loop_.Run();
  sampler.OnRecordingDisabled();
  sampler.ProvideCurrentSessionData(&uma_proto_);

  histogram_tester_.ExpectTotalCount(kMinAvailableMemoryMBHistogramName, 0);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMinAvailableMemoryMBHistogramName, 0);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMaxAvailableMemoryAfterMinMBHistogramName, 0);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMinAvailableMemoryPercentHistogramName, 0);
  histogram_tester_.ExpectTotalCount(
      kPerRecordMaxAvailableMemoryAfterMinPercentHistogramName, 0);
}

// Regression test for https://crbug.com/592201416: verifies that large standby
// page counts saturate instead of wrapping negative when cast to int for
// histogram recording.
TEST_F(WinSystemMemoryListMetricsProviderTest, SaturatedStandbyCounts) {
  constexpr uintptr_t kOverflowIntPages =
      static_cast<uintptr_t>(std::numeric_limits<int>::max()) + 100;

  EXPECT_CALL(getter_, Get(testing::_))
      .WillOnce([](SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        info = SYSTEM_MEMORY_LIST_INFORMATION{0};
        info.PageCountByPriority[0] = kOverflowIntPages;
        return STATUS_SUCCESS;
      })
      .WillOnce([quit_closure = run_loop_.QuitClosure()](
                    SYSTEM_MEMORY_LIST_INFORMATION& info) -> NTSTATUS {
        quit_closure.Run();
        return STATUS_ACCESS_DENIED;
      })
      .WillRepeatedly(testing::Return(STATUS_ACCESS_DENIED));

  TestSystemMemoryListMetricsProvider sampler(base::Milliseconds(100),
                                              base::Milliseconds(50), getter_);
  sampler.OnRecordingEnabled();
  run_loop_.Run();
  sampler.OnRecordingDisabled();

  // Saturated to INT_MAX -> recorded in the overflow bucket (500000000), not
  // wrapped negative into bucket 0.
  histogram_tester_.ExpectUniqueSample(
      base::StrCat({kStandbyListByPriorityCatString, "1"}), 500000000, 1);
  histogram_tester_.ExpectUniqueSample(kStandbyListCountHistogramName,
                                       500000000, 1);
}
