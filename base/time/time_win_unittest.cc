// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/time/time.h"

#include <windows.h>

#include <mmsystem.h>
#include <process.h>
#include <stdint.h>
#include <windows.foundation.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

#include "base/compiler_specific.h"
#include "base/threading/platform_thread.h"
#include "base/win/registry.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !defined(ARCH_CPU_ARM64)
#include <utility>

#include "base/containers/flat_map.h"
#include "base/time/time_override.h"
#endif

namespace base {
namespace {

// For TimeDelta::ConstexprInitialization
constexpr int kExpectedDeltaInMilliseconds = 10;
constexpr TimeDelta kConstexprTimeDelta =
    Milliseconds(kExpectedDeltaInMilliseconds);

class MockTimeTicks : public TimeTicks {
 public:
  static DWORD Ticker() {
    return static_cast<int>(InterlockedIncrement(&ticker_));
  }

  static void InstallTicker() {
    old_tick_function_ = SetMockTickFunction(&Ticker);
    ticker_ = -5;
  }

  static void UninstallTicker() { SetMockTickFunction(old_tick_function_); }

 private:
  static volatile LONG ticker_;
  static TickFunctionType old_tick_function_;
};

volatile LONG MockTimeTicks::ticker_;
MockTimeTicks::TickFunctionType MockTimeTicks::old_tick_function_;

HANDLE g_rollover_test_start;

unsigned __stdcall RolloverTestThreadMain(void* param) {
  int64_t counter = reinterpret_cast<int64_t>(param);
  DWORD rv = WaitForSingleObject(g_rollover_test_start, INFINITE);
  EXPECT_EQ(rv, WAIT_OBJECT_0);

  TimeTicks last = TimeTicks::Now();
  for (int index = 0; index < counter; index++) {
    TimeTicks now = TimeTicks::Now();
    int64_t milliseconds = (now - last).InMilliseconds();
    // This is a tight loop; we could have looped faster than our
    // measurements, so the time might be 0 millis.
    EXPECT_GE(milliseconds, 0);
    EXPECT_LT(milliseconds, 250);
    last = now;
  }
  return 0;
}

#if defined(_M_ARM64) && defined(__clang__)
#define ReadCycleCounter() _ReadStatusReg(ARM64_PMCCNTR_EL0)
#else
#define ReadCycleCounter() __rdtsc()
#endif

// Measure the performance of the CPU cycle counter so that we can compare it to
// the overhead of QueryPerformanceCounter. A hard-coded frequency is used
// because we don't care about the accuracy of the results, we just need to do
// the work. The amount of work is not exactly the same as in TimeTicks::Now
// (some steps are skipped) but that doesn't seem to materially affect the
// results.
TimeTicks GetTSC() {
  // Using a fake cycle counter frequency for test purposes.
  return TimeTicks() + Microseconds(ReadCycleCounter() *
                                    Time::kMicrosecondsPerSecond / 10000000);
}

}  // namespace

// This test spawns many threads, and can occasionally fail due to resource
// exhaustion in the presence of ASan.
#if defined(ADDRESS_SANITIZER)
#define MAYBE_WinRollover DISABLED_WinRollover
#else
#define MAYBE_WinRollover WinRollover
#endif
TEST(TimeTicks, MAYBE_WinRollover) {
  // The internal counter rolls over at ~49days.  We'll use a mock
  // timer to test this case.
  // Basic test algorithm:
  //   1) Set clock to rollover - N
  //   2) Create N threads
  //   3) Start the threads
  //   4) Each thread loops through TimeTicks() N times
  //   5) Each thread verifies integrity of result.

  const int kThreads = 8;
  // Use int64_t so we can cast into a void* without a compiler warning.
  const int64_t kChecks = 10;

  // It takes a lot of iterations to reproduce the bug!
  // (See bug 1081395)
  for (int loop = 0; loop < 4096; loop++) {
    // Setup
    MockTimeTicks::InstallTicker();
    g_rollover_test_start = CreateEvent(0, TRUE, FALSE, 0);
    std::array<HANDLE, kThreads> threads;

    for (int index = 0; index < kThreads; index++) {
      void* argument = reinterpret_cast<void*>(kChecks);
      unsigned thread_id;
      threads[index] = reinterpret_cast<HANDLE>(_beginthreadex(
          NULL, 0, RolloverTestThreadMain, argument, 0, &thread_id));
      EXPECT_NE((HANDLE)NULL, threads[index]);
    }

    // Start!
    SetEvent(g_rollover_test_start);

    // Wait for threads to finish
    for (int index = 0; index < kThreads; index++) {
      DWORD rv = WaitForSingleObject(threads[index], INFINITE);
      EXPECT_EQ(rv, WAIT_OBJECT_0);
      // Since using _beginthreadex() (as opposed to _beginthread),
      // an explicit CloseHandle() is supposed to be called.
      CloseHandle(threads[index]);
    }

    CloseHandle(g_rollover_test_start);

    // Teardown
    MockTimeTicks::UninstallTicker();
  }
}

TEST(TimeTicks, SubMillisecondTimers) {
  // IsHighResolution() is false on some systems.  Since the product still works
  // even if it's false, it makes this entire test questionable.
  if (!TimeTicks::IsHighResolution()) {
    return;
  }

  // Run kRetries attempts to see a sub-millisecond timer.
  constexpr int kRetries = 1000;
  for (int index = 0; index < kRetries; index++) {
    const TimeTicks start_time = TimeTicks::Now();
    TimeDelta delta;
    // Spin until the clock has detected a change.
    do {
      delta = TimeTicks::Now() - start_time;
    } while (delta.is_zero());
    if (!delta.InMilliseconds()) {
      return;
    }
  }
  ADD_FAILURE() << "Never saw a sub-millisecond timer.";
}

TEST(TimeTicks, TimeGetTimeCaps) {
  // Test some basic assumptions that we expect about how timeGetDevCaps works.

  TIMECAPS caps;
  MMRESULT status = timeGetDevCaps(&caps, sizeof(caps));
  ASSERT_EQ(static_cast<MMRESULT>(MMSYSERR_NOERROR), status);

  EXPECT_GE(static_cast<int>(caps.wPeriodMin), 1);
  EXPECT_GT(static_cast<int>(caps.wPeriodMax), 1);
  EXPECT_GE(static_cast<int>(caps.wPeriodMin), 1);
  EXPECT_GT(static_cast<int>(caps.wPeriodMax), 1);
  printf("timeGetTime range is %d to %dms\n", caps.wPeriodMin, caps.wPeriodMax);
}

TEST(TimeTicks, QueryPerformanceFrequency) {
  // Test some basic assumptions that we expect about QPF.

  LARGE_INTEGER frequency;
  BOOL rv;
  rv = QueryPerformanceFrequency(&frequency);
  EXPECT_EQ(TRUE, rv);
  EXPECT_GT(frequency.QuadPart, 1000000);  // Expect at least 1MHz
  printf("QueryPerformanceFrequency is %5.2fMHz\n",
         frequency.QuadPart / 1000000.0);

  LARGE_INTEGER frequency_next;
  rv = QueryPerformanceFrequency(&frequency_next);
  EXPECT_EQ(TRUE, rv);
  // Expect that the frequency doesn't change.
  EXPECT_EQ(frequency_next.QuadPart, frequency.QuadPart);
}

TEST(TimeTicks, TimerPerformance) {
  // Verify that various timer mechanisms can always complete quickly.
  // Note:  This is a somewhat arbitrary test.
  const int kLoops = 500000;

  typedef TimeTicks (*TestFunc)();
  struct TestCase {
    TestFunc func;
    const char* description;
  };
  // Cheating a bit here:  assumes sizeof(TimeTicks) == sizeof(Time)
  // in order to create a single test case list.
  static_assert(sizeof(TimeTicks) == sizeof(Time),
                "TimeTicks and Time must be the same size");
  std::vector<TestCase> cases;
  cases.push_back({reinterpret_cast<TestFunc>(&Time::Now), "Time::Now"});
  cases.push_back({&TimeTicks::Now, "TimeTicks::Now"});
  cases.push_back({&GetTSC, "CPUCycleCounter"});

  if (ThreadTicks::IsSupported()) {
    ThreadTicks::WaitUntilInitialized();
    cases.push_back(
        {reinterpret_cast<TestFunc>(&ThreadTicks::Now), "ThreadTicks::Now"});
  }

  // Warm up the CPU to its full clock rate so that we get accurate timing
  // information.
  DWORD start_tick = GetTickCount();
  const DWORD kWarmupMs = 50;
  for (;;) {
    DWORD elapsed = GetTickCount() - start_tick;
    if (elapsed > kWarmupMs) {
      break;
    }
  }

  for (const auto& test_case : cases) {
    TimeTicks start = TimeTicks::Now();
    for (int index = 0; index < kLoops; index++) {
      test_case.func();
    }
    TimeTicks stop = TimeTicks::Now();
    // Turning off the check for acceptible delays.  Without this check,
    // the test really doesn't do much other than measure.  But the
    // measurements are still useful for testing timers on various platforms.
    // The reason to remove the check is because the tests run on many
    // buildbots, some of which are VMs.  These machines can run horribly
    // slow, and there is really no value for checking against a max timer.
    // const int kMaxTime = 35;  // Maximum acceptible milliseconds for test.
    // EXPECT_LT((stop - start).InMilliseconds(), kMaxTime);
    UNSAFE_TODO(printf("%s: %1.2fus per call\n", test_case.description,
                       (stop - start).InMillisecondsF() * 1000 / kLoops));
  }
}

#if !defined(ARCH_CPU_ARM64)
// This test is disabled on Windows ARM64 systems because TSCTicksPerSecond is
// only used in Chromium for QueryThreadCycleTime, and QueryThreadCycleTime
// doesn't use a constant-rate timer on ARM64.
TEST(TimeTicks, TSCTicksPerSecond) {
  if (time_internal::HasConstantRateTSC()) {
    ThreadTicks::WaitUntilInitialized();

    // Read the CPU frequency from the registry.
    base::win::RegKey processor_key(
        HKEY_LOCAL_MACHINE,
        L"Hardware\\Description\\System\\CentralProcessor\\0", KEY_QUERY_VALUE);
    ASSERT_TRUE(processor_key.Valid());
    DWORD processor_mhz_from_registry;
    ASSERT_EQ(ERROR_SUCCESS,
              processor_key.ReadValueDW(L"~MHz", &processor_mhz_from_registry));

    // Expect the measured TSC frequency to be similar to the processor
    // frequency from the registry (0.5% error).
    double tsc_mhz_measured = time_internal::TSCTicksPerSecond() / 1e6;
    EXPECT_NEAR(tsc_mhz_measured, processor_mhz_from_registry,
                0.005 * processor_mhz_from_registry);
  }
}

// Deterministic fake clock for testing `time_internal::TSCTicksPerSecond()`.
// Tests configure processor identity, per-core TSC offsets, QPC/TSC values, and
// mid-read migration behavior on an instance installed via
// `time_internal::ScopedTSCCalibrationClockForTesting`.
class FakeTSCCalibrationClock : public time_internal::TSCCalibrationClock {
 public:
  static constexpr int64_t kQpf = 10'000'000;            // 10 MHz
  static constexpr double kTrueTscHz = 3'000'000'000.0;  // 3.0 GHz

  // time_internal::TSCCalibrationClock:
  uint64_t ReadTSC() override {
    int64_t offset = 0;
    if (auto it = tsc_offsets_.find(current_proc_); it != tsc_offsets_.end()) {
      offset = it->second;
    }
    return static_cast<uint64_t>(static_cast<int64_t>(base_tsc_) + offset);
  }

  int64_t ReadQPC() override { return qpc_; }

  int64_t ReadQPF() override { return kQpf; }

  ProcessorId GetProcessor() override {
    const ProcessorId result = current_proc_;
    if (migrate_after_get_proc_count_ > 0) {
      --migrate_after_get_proc_count_;
      std::swap(current_proc_, migrate_to_proc_);
    }
    return result;
  }

  void AdvanceTime(double seconds) {
    qpc_ += static_cast<int64_t>(seconds * kQpf);
    base_tsc_ += static_cast<uint64_t>(seconds * kTrueTscHz);
  }

  void SetProcessor(uint16_t group, uint8_t number) {
    current_proc_ = {group, number};
  }

  void SetTscOffset(uint16_t group, uint8_t number, int64_t offset) {
    tsc_offsets_[{group, number}] = offset;
  }

  int64_t qpc() const { return qpc_; }
  void set_qpc(int64_t qpc) { qpc_ = qpc; }
  void advance_qpc(double seconds) {
    qpc_ += static_cast<int64_t>(seconds * kQpf);
  }

  uint64_t base_tsc() const { return base_tsc_; }
  void set_base_tsc(uint64_t base_tsc) { base_tsc_ = base_tsc; }

  void set_mid_read_migration(int count, ProcessorId target) {
    migrate_after_get_proc_count_ = count;
    migrate_to_proc_ = target;
  }

 private:
  int64_t qpc_ = 100'000'000;
  uint64_t base_tsc_ = 100'000'000'000ULL;
  ProcessorId current_proc_{0, 0};
  flat_map<ProcessorId, int64_t> tsc_offsets_;
  // When > 0, GetProcessor() swaps `current_proc_` with `migrate_to_proc_` on
  // each call (after capturing the return value) to simulate mid-read
  // migration across one or more attempts.
  int migrate_after_get_proc_count_ = 0;
  ProcessorId migrate_to_proc_{0, 1};
};

class TSCTicksPerSecondCalibrationTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    if (!time_internal::HasConstantRateTSC()) {
      GTEST_SKIP() << "CPU does not report constant-rate TSC.";
    }
  }
};

TEST_F(TSCTicksPerSecondCalibrationTest, SameCoreCalibration) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.049);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.002);  // Total 51 ms.
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);

  // Subsequent calls return the cached value without re-reading clocks.
  clock.set_qpc(-1);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, CrossCoreNegativeTscSkew) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  // Simulate a 5-billion-tick (~1.67 s) lag on core 1 relative to core 0
  // (crbug.com/590396774).
  clock.SetTscOffset(0, 0, 0);
  clock.SetTscOffset(0, 1, -5'000'000'000LL);

  // Record baseline on core 0.
  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Migrate to core 1 after 100 ms: must record a separate baseline for core 1
  // rather than comparing against core 0 (which would DCHECK/underflow).
  clock.AdvanceTime(0.100);
  clock.SetProcessor(0, 1);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Returning to core 0 calibrates immediately against core 0's baseline.
  clock.AdvanceTime(0.010);
  clock.SetProcessor(0, 0);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, CrossCorePositiveTscSkew) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  // Simulate a 5-billion-tick lead on core 1 relative to core 0, which without
  // per-core baselines would silently cache a bogus ~53 GHz frequency.
  clock.SetTscOffset(0, 0, 0);
  clock.SetTscOffset(0, 1, 5'000'000'000LL);

  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Migrate to core 1 after 100 ms: records core 1's own baseline.
  clock.AdvanceTime(0.100);
  clock.SetProcessor(0, 1);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Staying on core 1 for >= 50 ms calibrates accurately on core 1.
  clock.AdvanceTime(0.060);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, SameCoreBackwardTscResetsBaseline) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Advance QPC past 50 ms, but move TSC backwards (e.g., suspend/resume or VM
  // migration). Must not DCHECK or underflow.
  clock.advance_qpc(0.100);
  clock.set_base_tsc(clock.base_tsc() - 5'000'000'000ULL);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Next valid >= 50 ms interval calibrates cleanly from the reset baseline.
  clock.AdvanceTime(0.100);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, SameCoreStalledTscResetsBaseline) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // QPC advances but TSC does not move at all.
  clock.advance_qpc(0.100);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.100);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, NegativeQpcPreservesBaseline) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Transient negative QPC reading is ignored without discarding the existing
  // baseline.
  const int64_t saved_qpc = clock.qpc();
  clock.set_qpc(-9'953'097'487'266'050LL);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Restoring QPC and advancing past 50 ms calibrates immediately from the
  // original baseline.
  clock.set_qpc(saved_qpc);
  clock.AdvanceTime(0.100);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, BackwardQpcResetsBaseline) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // QPC stepping backwards drops the stale baseline and records a fresh one.
  clock.set_qpc(clock.qpc() - 1'000'000);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.100);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, MidReadMigrationRetried) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetTscOffset(0, 0, 0);
  clock.SetTscOffset(0, 1, -5'000'000'000LL);
  clock.SetProcessor(0, 0);

  // First attempt migrates mid-read (proc_before=0, proc_after=1); second
  // attempt stays on core 1 and records a clean baseline for core 1.
  clock.set_mid_read_migration(1, {0, 1});
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.100);
  // Already on core 1, matching the clean baseline.
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, MidReadMigrationExhaustsRetries) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetTscOffset(0, 0, 0);
  clock.SetTscOffset(0, 1, -5'000'000'000LL);
  clock.SetProcessor(0, 0);

  // Alternate cores on every GetProcessor() call across all 3 retry attempts
  // (6 calls total) so no attempt succeeds and no baseline is recorded.
  clock.set_mid_read_migration(6, {0, 1});
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Because no baseline was recorded above, the next call after 100 ms records
  // the initial clean baseline instead of calibrating immediately.
  clock.AdvanceTime(0.100);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.100);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}

TEST_F(TSCTicksPerSecondCalibrationTest, MultiProcessorGroupDistinguished) {
  FakeTSCCalibrationClock clock;
  time_internal::ScopedTSCCalibrationClockForTesting override(clock);

  clock.SetTscOffset(0, 0, 0);
  clock.SetTscOffset(1, 0, -5'000'000'000LL);

  clock.SetProcessor(0, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  // Same processor number (0) in a different processor group (1) must be
  // treated as a distinct processor rather than compared against group 0.
  clock.AdvanceTime(0.100);
  clock.SetProcessor(1, 0);
  EXPECT_EQ(time_internal::TSCTicksPerSecond(), 0.0);

  clock.AdvanceTime(0.100);
  EXPECT_DOUBLE_EQ(time_internal::TSCTicksPerSecond(),
                   FakeTSCCalibrationClock::kTrueTscHz);
}
#endif

TEST(TimeTicks, FromQPCValue) {
  if (!TimeTicks::IsHighResolution()) {
    return;
  }

  LARGE_INTEGER frequency;
  ASSERT_TRUE(QueryPerformanceFrequency(&frequency));
  const int64_t ticks_per_second = frequency.QuadPart;
  ASSERT_GT(ticks_per_second, 0);

  // Generate the tick values to convert, advancing the tick count by varying
  // amounts.  These values will ensure that both the fast and overflow-safe
  // conversion logic in FromQPCValue() is tested, and across the entire range
  // of possible QPC tick values.
  std::vector<int64_t> test_cases;
  test_cases.push_back(0);

  // Build the test cases.
  {
    const int kNumAdvancements = 100;
    int64_t ticks = 0;
    int64_t ticks_increment = 10;
    for (int i = 0; i < kNumAdvancements; ++i) {
      test_cases.push_back(ticks);
      ticks += ticks_increment;
      ticks_increment = ticks_increment * 6 / 5;
    }
    test_cases.push_back(Time::kQPCOverflowThreshold - 1);
    test_cases.push_back(Time::kQPCOverflowThreshold);
    test_cases.push_back(Time::kQPCOverflowThreshold + 1);
    ticks = Time::kQPCOverflowThreshold + 10;
    ticks_increment = 10;
    for (int i = 0; i < kNumAdvancements; ++i) {
      test_cases.push_back(ticks);
      ticks += ticks_increment;
      ticks_increment = ticks_increment * 6 / 5;
    }
    test_cases.push_back(std::numeric_limits<int64_t>::max());
  }

  // Test that the conversions using FromQPCValue() match those computed here
  // using simple floating-point arithmetic.  The floating-point math provides
  // enough precision for all reasonable values to confirm that the
  // implementation is correct to the microsecond, and for "very large" values
  // it confirms that the answer is very close to correct.
  for (int64_t ticks : test_cases) {
    const double expected_microseconds_since_origin =
        (static_cast<double>(ticks) * Time::kMicrosecondsPerSecond) /
        ticks_per_second;
    const TimeTicks converted_value = TimeTicks::FromQPCValue(ticks);
    const double converted_microseconds_since_origin =
        (converted_value - TimeTicks()).InMicrosecondsF();
    // When we test with very large numbers we end up in a range where adjacent
    // double values are far apart - 512.0 apart in one test failure. In that
    // situation it makes no sense for our epsilon to be 1.0 - it should be
    // the difference between adjacent doubles.
    double epsilon = nextafter(expected_microseconds_since_origin, INFINITY) -
                     expected_microseconds_since_origin;
    // Epsilon must be at least 1.0 because converted_microseconds_since_origin
    // comes from an integral value, and expected_microseconds_since_origin is
    // a double that is expected to be up to 0.999 larger. In addition, due to
    // multiple roundings in the double calculation the actual error can be
    // slightly larger than 1.0, even when the converted value is perfect. This
    // epsilon value was chosen because it is slightly larger than the error
    // seen in a test failure caused by the double rounding.
    epsilon = std::max(epsilon, 1.002);
    EXPECT_NEAR(expected_microseconds_since_origin,
                converted_microseconds_since_origin, epsilon)
        << "ticks=" << ticks << ", to be converted via logic path: "
        << (ticks < Time::kQPCOverflowThreshold ? "FAST" : "SAFE");
  }
}

TEST(TimeDelta, ConstexprInitialization) {
  // Make sure that TimeDelta works around crbug.com/635974
  EXPECT_EQ(kExpectedDeltaInMilliseconds, kConstexprTimeDelta.InMilliseconds());
}

TEST(TimeDelta, FromFileTime) {
  FILETIME ft;
  ft.dwLowDateTime = 1001;
  ft.dwHighDateTime = 0;

  // 100100 ns ~= 100 us.
  EXPECT_EQ(Microseconds(100), TimeDelta::FromFileTime(ft));

  ft.dwLowDateTime = 0;
  ft.dwHighDateTime = 1;

  // 2^32 * 100 ns ~= 2^32 * 10 us.
  EXPECT_EQ(Microseconds((1ull << 32) / 10), TimeDelta::FromFileTime(ft));
}

TEST(TimeDelta, FromWinrtDateTime) {
  ABI::Windows::Foundation::DateTime dt;
  dt.UniversalTime = 0;

  // 0 UniversalTime = no delta since epoch.
  EXPECT_EQ(TimeDelta(), TimeDelta::FromWinrtDateTime(dt));

  dt.UniversalTime = 101;

  // 101 * 100 ns ~= 10.1 microseconds.
  EXPECT_EQ(Microseconds(10.1), TimeDelta::FromWinrtDateTime(dt));
}

TEST(TimeDelta, ToWinrtDateTime) {
  auto time_delta = Seconds(0);

  // No delta since epoch = 0 DateTime.
  EXPECT_EQ(0, time_delta.ToWinrtDateTime().UniversalTime);

  time_delta = Microseconds(10);

  // 10 microseconds = 100 * 100 ns.
  EXPECT_EQ(100, time_delta.ToWinrtDateTime().UniversalTime);
}

TEST(TimeDelta, FromWinrtTimeSpan) {
  ABI::Windows::Foundation::TimeSpan ts;
  ts.Duration = 0;

  // 0.
  EXPECT_EQ(TimeDelta(), TimeDelta::FromWinrtTimeSpan(ts));

  ts.Duration = 101;

  // 101 * 100 ns ~= 10.1 microseconds.
  EXPECT_EQ(Microseconds(10.1), TimeDelta::FromWinrtTimeSpan(ts));
}

TEST(TimeDelta, ToWinrtTimeSpan) {
  auto time_delta = Seconds(0);

  // 0.
  EXPECT_EQ(0, time_delta.ToWinrtTimeSpan().Duration);

  time_delta = Microseconds(10);

  // 10 microseconds = 100 * 100 ns.
  EXPECT_EQ(100, time_delta.ToWinrtTimeSpan().Duration);
}

}  // namespace base
