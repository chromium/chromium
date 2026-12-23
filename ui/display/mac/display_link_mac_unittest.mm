// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/display/mac/display_link_mac.h"

#include <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/mac/mac_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/display/display_features.h"
#include "ui/display/mac/ca_display_link_mac.h"
#include "ui/display/types/display_constants.h"

namespace ui {
namespace {

// The DisplayLinkMac implementation that DisplayLinkMac::GetForDisplay()
// returns, selected through feature flags.
enum class DisplayLinkKind {
  // Default: CVDisplayLinkMac.
  kCVDisplayLink,
  // CADisplayLinkMac created in the GPU process. Requires macOS 15.0+.
  kCADisplayLinkInGpu,
};

std::string DisplayLinkKindToString(
    const testing::TestParamInfo<DisplayLinkKind>& info) {
  switch (info.param) {
    case DisplayLinkKind::kCVDisplayLink:
      return "CVDisplayLink";
    case DisplayLinkKind::kCADisplayLinkInGpu:
      return "CADisplayLinkInGpu";
  }
}

// Exercises the real DisplayLinkMac implementations against the main display.
// These tests need a display and a WindowServer connection, so they skip when
// no main display is available.
class DisplayLinkMacTest : public testing::TestWithParam<DisplayLinkKind> {
 protected:
  void SetUp() override {
    switch (GetParam()) {
      case DisplayLinkKind::kCVDisplayLink:
        features_.InitAndDisableFeature(display::features::kCADisplayLinkInGpu);
        break;
      case DisplayLinkKind::kCADisplayLinkInGpu:
        features_.InitAndEnableFeature(display::features::kCADisplayLinkInGpu);
        break;
    }
  }

  // Returns false if the current platform cannot provide the requested kind.
  bool IsSupported() const {
    if (GetParam() == DisplayLinkKind::kCADisplayLinkInGpu) {
      return DisplayLinkMac::SupportsCADisplayLinkInGPU();
    }
    return true;
  }

  // CADisplayLink delivers callbacks through the CFRunLoop of the thread that
  // created it, and CVDisplayLink posts them back to the registering thread,
  // so the main thread needs a UI message pump.
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  base::test::ScopedFeatureList features_;
};

// Verifies that a DisplayLinkMac can be created for the main display and that
// an invalid display ID is rejected.
TEST_P(DisplayLinkMacTest, DisplayLinkCreation) {
  if (!IsSupported()) {
    GTEST_SKIP() << "Not supported on this macOS version";
  }

  const CGDirectDisplayID display_id = CGMainDisplayID();
  if (display_id == kCGNullDirectDisplay) {
    GTEST_SKIP() << "No main display";
  }

  scoped_refptr<DisplayLinkMac> display_link =
      DisplayLinkMac::GetForDisplay(display_id);
  EXPECT_TRUE(display_link);

  // Negative IDs are internal sentinels such as display::kInvalidDisplayId
  // and must never produce a display link.
  EXPECT_FALSE(DisplayLinkMac::GetForDisplay(display::kInvalidDisplayId));
}

// Creates a DisplayLinkMac for the main display, registers a VSync callback,
// and collects a batch of callbacks. After skipping a few warm-up callbacks,
// verifies that the average interval between callbacks matches the interval
// reported in VSyncParamsMac, both for the times the callbacks arrive and for
// the timebases the display link reports. Then destroys the VSyncCallbackMac
// and verifies that no further callbacks arrive.
TEST_P(DisplayLinkMacTest, CallbackIntervalIsAccurate) {
  // Leading VSync callbacks that are excluded from the interval checks because
  // their timing includes the display link start-up latency.
  constexpr size_t kWarmUpCallbacks = 5;
  // Number of VSync callbacks after the warm-up that the intervals are
  // averaged over.
  constexpr size_t kMeasuredCallbacks = 20;
  constexpr size_t kCallbacksToCollect = kWarmUpCallbacks + kMeasuredCallbacks;
  // Maximum allowed difference between the average measured interval and the
  // reported interval. For callback arrival times this is a lower bound; see
  // max_arrival_interval_error below.
  constexpr base::TimeDelta kMaxIntervalError = base::Milliseconds(3);
  // The test fails if the callbacks are not all received within this time.
  constexpr base::TimeDelta kCallbackTimeout = base::Seconds(5);

  if (!IsSupported()) {
    GTEST_SKIP() << "Not supported on this macOS version";
  }

  const CGDirectDisplayID display_id = CGMainDisplayID();
  if (display_id == kCGNullDirectDisplay) {
    GTEST_SKIP() << "No main display";
  }

  scoped_refptr<DisplayLinkMac> display_link =
      DisplayLinkMac::GetForDisplay(display_id);
  ASSERT_TRUE(display_link);
  const base::TimeDelta refresh_interval = display_link->GetRefreshInterval();
  EXPECT_TRUE(refresh_interval.is_positive());

  struct Sample {
    base::TimeTicks arrival_time;
    VSyncParamsMac params;
  };
  std::vector<Sample> samples;
  base::RunLoop run_loop;
  std::unique_ptr<VSyncCallbackMac> vsync_callback =
      display_link->RegisterCallback(
          base::BindLambdaForTesting([&](VSyncParamsMac params) {
            samples.push_back({base::TimeTicks::Now(), params});
            if (samples.size() >= kCallbacksToCollect) {
              run_loop.Quit();
            }
          }));
  ASSERT_TRUE(vsync_callback);

  {
    // If the callbacks do not all arrive in time, the run loop times out and
    // the test fails instead of hanging.
    base::test::ScopedRunLoopTimeout run_loop_timeout(FROM_HERE,
                                                      kCallbackTimeout);
    run_loop.Run();
  }
  ASSERT_GE(samples.size(), kCallbacksToCollect);

  // Diagnostics attached to every failure: measured arrival deltas alongside
  // the deltas of the timebases reported by the display link itself.
  std::string sample_log;
  for (size_t i = 1; i < samples.size(); ++i) {
    sample_log += base::StringPrintf(
        "\n  #%zu arrival_delta=%.3fms reported_timebase_delta=%.3fms "
        "reported_interval=%.3fms",
        i,
        (samples[i].arrival_time - samples[i - 1].arrival_time)
            .InMillisecondsF(),
        (samples[i].params.callback_timebase -
         samples[i - 1].params.callback_timebase)
            .InMillisecondsF(),
        samples[i].params.callback_interval.InMillisecondsF());
  }

  // Individual intervals jitter by a few milliseconds: arrivals with thread
  // scheduling, and CVDisplayLinkMac's reported timebases because they are
  // derived from the callback time rather than the hardware VSync. Averaging
  // over the measured callbacks cancels the jitter, while a wrong rate or a
  // stall still shows up, so all checks below use the average interval
  // (last time - first time) / (number of intervals) over
  // samples[kWarmUpCallbacks, kCallbacksToCollect).
  const Sample& first = samples[kWarmUpCallbacks];
  const Sample& last = samples[kCallbacksToCollect - 1];
  const size_t interval_count = kMeasuredCallbacks - 1;

  // The expected interval is the average of the intervals the display link
  // reported, falling back to the display refresh interval if the display
  // link did not report valid times.
  base::TimeDelta reported_interval_sum;
  size_t reported_interval_count = 0;
  for (size_t i = kWarmUpCallbacks; i < kCallbacksToCollect; ++i) {
    if (samples[i].params.callback_times_valid) {
      reported_interval_sum += samples[i].params.callback_interval;
      ++reported_interval_count;
    }
  }
  const base::TimeDelta expected_interval =
      reported_interval_count > 0
          ? reported_interval_sum / reported_interval_count
          : refresh_interval;

  // (1) Delivery to the registering thread. Arrival times include thread
  // hopping and scheduling delays on top of the display link's own timing, so
  // allow the larger of kMaxIntervalError and half the expected interval.
  const base::TimeDelta max_arrival_interval_error =
      std::max(kMaxIntervalError, expected_interval / 2);
  const base::TimeDelta average_arrival_interval =
      (last.arrival_time - first.arrival_time) / interval_count;
  EXPECT_LE((average_arrival_interval - expected_interval).magnitude(),
            max_arrival_interval_error)
      << "Average arrival interval " << average_arrival_interval
      << ", expected " << expected_interval << sample_log;

  // (2) The display link's own timing.
  if (first.params.callback_times_valid && last.params.callback_times_valid) {
    const base::TimeDelta average_timebase_interval =
        (last.params.callback_timebase - first.params.callback_timebase) /
        interval_count;
    EXPECT_LE((average_timebase_interval - expected_interval).magnitude(),
              kMaxIntervalError)
        << "Average reported timebase interval " << average_timebase_interval
        << ", expected " << expected_interval << sample_log;
  }

  // Destroying the VSyncCallbackMac unregisters it. Pump the run loop for a
  // few frames' worth of time and verify that no more callbacks arrive.
  vsync_callback.reset();
  const size_t sample_count_after_reset = samples.size();

  base::RunLoop idle_loop;
  task_environment_.GetMainThreadTaskRunner()->PostDelayedTask(
      FROM_HERE, idle_loop.QuitClosure(), base::Milliseconds(300));
  idle_loop.Run();
  EXPECT_EQ(samples.size(), sample_count_after_reset);
}

TEST_P(DisplayLinkMacTest, ComputeDisplayTime) {
  if (!IsSupported()) {
    GTEST_SKIP() << "Not supported on this macOS version";
  }

  const CGDirectDisplayID display_id = CGMainDisplayID();
  if (display_id == kCGNullDirectDisplay) {
    GTEST_SKIP() << "No main display";
  }

  constexpr base::TimeDelta kInterval = base::Milliseconds(16);
  constexpr base::TimeDelta kBuffer = DisplayLinkMac::kLatchBufferTime;
  const base::TimeTicks kBaseTime = base::TimeTicks() + base::Milliseconds(100);

  if (GetParam() == DisplayLinkKind::kCVDisplayLink) {
    scoped_refptr<DisplayLinkMac> display_link =
        DisplayLinkMac::GetForDisplay(display_id);
    ASSERT_TRUE(display_link);
    EXPECT_FALSE(display_link->HasPostVSyncLatchWindow());

    // CVDisplayLink: current_display_time is ~0.5x interval ahead of callback
    // and next_display_time is ~1.5x interval ahead.
    const base::TimeTicks current_display = kBaseTime + base::Milliseconds(8);
    const base::TimeTicks next_display = current_display + kInterval;
    const base::TimeTicks deadline = current_display - kBuffer;

    // Missing timing info falls back to latch_time.
    EXPECT_EQ(kBaseTime,
              display_link->ComputeDisplayTime(kBaseTime, current_display,
                                               base::TimeTicks(), kInterval));
    EXPECT_EQ(current_display, display_link->ComputeDisplayTime(
                                   current_display, current_display,
                                   next_display, base::TimeDelta()));

    // On-time commit before (current_display - kLatchBufferTime).
    EXPECT_EQ(next_display, display_link->ComputeDisplayTime(
                                deadline - base::Microseconds(1),
                                current_display, next_display, kInterval));

    // Exact boundary lands on (next_display - kLatchBufferTime - kInterval),
    // which SnappedToNextTick keeps at next_display.
    EXPECT_EQ(next_display,
              display_link->ComputeDisplayTime(deadline, current_display,
                                               next_display, kInterval));

    // Past the latch deadline by 1 us snaps to the tick after next_display.
    EXPECT_EQ(next_display + kInterval,
              display_link->ComputeDisplayTime(deadline + base::Microseconds(1),
                                               current_display, next_display,
                                               kInterval));

    // Commit past current_display but before (next_display - kLatchBufferTime)
    // displays at (next_display + kInterval).
    EXPECT_EQ(next_display + kInterval,
              display_link->ComputeDisplayTime(
                  current_display + base::Milliseconds(2), current_display,
                  next_display, kInterval));

    // Commit past (next_display - kLatchBufferTime) misses another VSync.
    EXPECT_EQ(next_display + 2 * kInterval,
              display_link->ComputeDisplayTime(
                  next_display - kBuffer + base::Microseconds(1),
                  current_display, next_display, kInterval));

    // Stale next_display multiple intervals in the past snaps forward.
    EXPECT_EQ(next_display + 3 * kInterval,
              display_link->ComputeDisplayTime(
                  next_display + kInterval + base::Milliseconds(5),
                  current_display, next_display, kInterval));
  } else {
    // Call CADisplayLinkMac::GetForDisplay() directly instead of
    // DisplayLinkMac::GetForDisplay() so the test skips rather than silently
    // falling back to CVDisplayLinkMac when CADisplayLink is unavailable.
    scoped_refptr<DisplayLinkMac> display_link =
        CADisplayLinkMac::GetForDisplay(display_id);
    if (!display_link) {
      GTEST_SKIP() << "CADisplayLink is unavailable on this display";
    }
    EXPECT_TRUE(display_link->HasPostVSyncLatchWindow());

    // CADisplayLink: next_display_time is ~1x interval ahead of callback.
    const base::TimeTicks current_display = kBaseTime;
    const base::TimeTicks next_display = kBaseTime + kInterval;

    // Missing timing info falls back to latch_time.
    EXPECT_EQ(kBaseTime,
              display_link->ComputeDisplayTime(kBaseTime, current_display,
                                               base::TimeTicks(), kInterval));
    EXPECT_EQ(kBaseTime,
              display_link->ComputeDisplayTime(
                  kBaseTime, current_display, next_display, base::TimeDelta()));

    // On-time commit before next_display stays on next_display.
    EXPECT_EQ(next_display, display_link->ComputeDisplayTime(
                                kBaseTime + base::Milliseconds(3),
                                current_display, next_display, kInterval));

    // Exact next_display boundary does not push to the next tick.
    EXPECT_EQ(next_display,
              display_link->ComputeDisplayTime(next_display, current_display,
                                               next_display, kInterval));

    // Past next_display by 1 us snaps to the next tick.
    EXPECT_EQ(next_display + kInterval,
              display_link->ComputeDisplayTime(
                  next_display + base::Microseconds(1), current_display,
                  next_display, kInterval));

    // Stale next_display multiple intervals in the past snaps forward.
    EXPECT_EQ(next_display + 3 * kInterval,
              display_link->ComputeDisplayTime(
                  next_display + 2 * kInterval + base::Milliseconds(3),
                  current_display, next_display, kInterval));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         DisplayLinkMacTest,
                         testing::Values(DisplayLinkKind::kCVDisplayLink,
                                         DisplayLinkKind::kCADisplayLinkInGpu),
                         DisplayLinkKindToString);

TEST(DisplayLinkMacVersionTest, SupportsCADisplayLinkInGPU) {
  {
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(display::features::kCADisplayLinkInGpu);
    EXPECT_FALSE(DisplayLinkMac::SupportsCADisplayLinkInGPU());
  }

  if (!@available(macOS 14.0, *)) {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        display::features::kCADisplayLinkInGpu,
        {{display::features::kCADisplayLinkInGpuMinMacOSMajorVersion.name,
          "13"}});
    EXPECT_FALSE(DisplayLinkMac::SupportsCADisplayLinkInGPU());
    return;
  }

  // Default minimum macOS major version is 15.
  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(display::features::kCADisplayLinkInGpu);
    EXPECT_EQ(DisplayLinkMac::SupportsCADisplayLinkInGPU(),
              base::mac::MacOSMajorVersion() >= 15);
  }

  const int current_major = base::mac::MacOSMajorVersion();
  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        display::features::kCADisplayLinkInGpu,
        {{display::features::kCADisplayLinkInGpuMinMacOSMajorVersion.name,
          base::NumberToString(current_major)}});
    EXPECT_TRUE(DisplayLinkMac::SupportsCADisplayLinkInGPU());
  }

  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        display::features::kCADisplayLinkInGpu,
        {{display::features::kCADisplayLinkInGpuMinMacOSMajorVersion.name,
          base::NumberToString(current_major + 1)}});
    EXPECT_FALSE(DisplayLinkMac::SupportsCADisplayLinkInGPU());
  }
}

class StubDisplayLinkMac : public DisplayLinkMac {
 public:
  std::unique_ptr<VSyncCallbackMac> RegisterCallback(
      VSyncCallbackMac::Callback callback) override {
    return nullptr;
  }
  base::TimeDelta GetRefreshInterval() const override {
    return base::Hertz(60);
  }
  void GetRefreshIntervalRange(base::TimeDelta& min_interval,
                               base::TimeDelta& max_interval,
                               base::TimeDelta& granularity) const override {}
  void SetPreferredInterval(base::TimeDelta interval) override {}
  base::TimeTicks GetCurrentTime() const override { return base::TimeTicks(); }

 protected:
  ~StubDisplayLinkMac() override = default;
};

TEST(DisplayLinkMacComputeDisplayTimeTest, BaseClassReturnsLatchTime) {
  scoped_refptr<DisplayLinkMac> display_link =
      base::MakeRefCounted<StubDisplayLinkMac>();
  EXPECT_FALSE(display_link->HasPostVSyncLatchWindow());
  const base::TimeTicks latch_time = base::TimeTicks() + base::Milliseconds(50);
  const base::TimeTicks current_display =
      base::TimeTicks() + base::Milliseconds(60);
  const base::TimeTicks next_display =
      base::TimeTicks() + base::Milliseconds(76);
  EXPECT_EQ(latch_time, display_link->ComputeDisplayTime(
                            latch_time, current_display, next_display,
                            base::Milliseconds(16)));
}

TEST(DisplayLinkMacComputeDisplayTimeTest, CADisplayLinkMissingTimingInfo) {
  const base::TimeTicks latch_time =
      base::TimeTicks() + base::Milliseconds(100);
  const base::TimeTicks next_display =
      base::TimeTicks() + base::Milliseconds(116);
  constexpr base::TimeDelta kInterval = base::Milliseconds(16);

  EXPECT_EQ(latch_time, CADisplayLinkMac::ComputeCADisplayTime(
                            latch_time, next_display, base::TimeDelta()));
  EXPECT_EQ(latch_time, CADisplayLinkMac::ComputeCADisplayTime(
                            latch_time, next_display, -kInterval));
  EXPECT_EQ(latch_time, CADisplayLinkMac::ComputeCADisplayTime(
                            latch_time, base::TimeTicks(), kInterval));
}

TEST(DisplayLinkMacComputeDisplayTimeTest,
     CADisplayLinkOnTimeAndMissedDeadline) {
  constexpr base::TimeDelta kInterval = base::Milliseconds(16);
  const base::TimeTicks next_display =
      base::TimeTicks() + base::Milliseconds(116);

  // Well before next_display.
  EXPECT_EQ(next_display, CADisplayLinkMac::ComputeCADisplayTime(
                              next_display - base::Milliseconds(10),
                              next_display, kInterval));

  // Just before next_display stays on next_display.
  EXPECT_EQ(next_display,
            CADisplayLinkMac::ComputeCADisplayTime(
                next_display - base::Microseconds(1), next_display, kInterval));

  // Exact next_display boundary stays on next_display.
  EXPECT_EQ(next_display, CADisplayLinkMac::ComputeCADisplayTime(
                              next_display, next_display, kInterval));

  // 1 us past next_display snaps to the following VSync.
  EXPECT_EQ(next_display + kInterval,
            CADisplayLinkMac::ComputeCADisplayTime(
                next_display + base::Microseconds(1), next_display, kInterval));
}

TEST(DisplayLinkMacComputeDisplayTimeTest, CADisplayLinkStaleNextDisplayTime) {
  constexpr base::TimeDelta kInterval = base::Milliseconds(16);
  const base::TimeTicks next_display =
      base::TimeTicks() + base::Milliseconds(116);

  // Two intervals + 3 ms later snaps to the third tick.
  EXPECT_EQ(next_display + 3 * kInterval,
            CADisplayLinkMac::ComputeCADisplayTime(
                next_display + 2 * kInterval + base::Milliseconds(3),
                next_display, kInterval));

  // Exact multiple of kInterval stays on that tick.
  EXPECT_EQ(next_display + 2 * kInterval,
            CADisplayLinkMac::ComputeCADisplayTime(next_display + 2 * kInterval,
                                                   next_display, kInterval));

  // 1 us past the second tick snaps to the third tick.
  EXPECT_EQ(next_display + 3 * kInterval,
            CADisplayLinkMac::ComputeCADisplayTime(
                next_display + 2 * kInterval + base::Microseconds(1),
                next_display, kInterval));
}

}  // namespace
}  // namespace ui
