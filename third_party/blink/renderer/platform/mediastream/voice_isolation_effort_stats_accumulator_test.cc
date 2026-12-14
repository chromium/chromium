// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mediastream/voice_isolation_effort_stats_accumulator.h"

#include <stddef.h>

#include <optional>

#include "testing/gtest/include/gtest/gtest.h"

namespace blink {

TEST(VoiceIsolationEffortStatsAccumulatorTest, DefaultsToNullopt) {
  constexpr size_t kBufferFrames = 480u;

  // A freshly constructed accumulator reports std::nullopt for all getters.
  VoiceIsolationEffortStatsAccumulator accumulator;
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // Updating with std::nullopt keeps all getters at std::nullopt.
  accumulator.Update(kBufferFrames, std::nullopt);
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest, IgnoresZeroFrameBuffers) {
  constexpr size_t kZeroFrames = 0u;
  constexpr size_t kBufferFrames = 480u;
  constexpr double kFirstEffort = 0.4;
  constexpr double kIgnoredEffort = 0.9;

  // A zero-frame buffer on an empty accumulator leaves all stats unset.
  VoiceIsolationEffortStatsAccumulator accumulator;
  accumulator.Update(kZeroFrames, kIgnoredEffort);
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // After a valid buffer, subsequent zero-frame updates (with a value or with
  // std::nullopt) leave the latest reading and interval aggregates unchanged.
  accumulator.Update(kBufferFrames, kFirstEffort);
  accumulator.Update(kZeroFrames, kIgnoredEffort);
  accumulator.Update(kZeroFrames, std::nullopt);
  EXPECT_EQ(accumulator.latest(), kFirstEffort);
  EXPECT_EQ(accumulator.average(), kFirstEffort);
  EXPECT_EQ(accumulator.minimum(), kFirstEffort);
  EXPECT_EQ(accumulator.maximum(), kFirstEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     WeightsAverageByFrameCountAndPreservesIntervalAcrossNullopt) {
  constexpr size_t kShortBufferFrames = 480u;
  constexpr size_t kLongBufferFrames = 960u;
  constexpr double kFirstEffort = 0.4;
  constexpr double kSecondEffort = 0.7;
  constexpr double kThirdEffort = 0.9;
  constexpr double kExpectedWeightedAverage = 0.6;
  constexpr double kExpectedResumedAverage = 0.675;

  // Record two active buffers of unequal length (480 frames at 0.4 and 960
  // frames at 0.7); the frame-weighted average is
  // (480 * 0.4 + 960 * 0.7) / 1440 = 0.6.
  VoiceIsolationEffortStatsAccumulator accumulator;
  accumulator.Update(kShortBufferFrames, kFirstEffort);
  accumulator.Update(kLongBufferFrames, kSecondEffort);

  EXPECT_EQ(accumulator.latest(), kSecondEffort);
  ASSERT_TRUE(accumulator.average().has_value());
  EXPECT_DOUBLE_EQ(*accumulator.average(), kExpectedWeightedAverage);
  EXPECT_EQ(accumulator.minimum(), kFirstEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // A buffer with std::nullopt masks all getters to std::nullopt while keeping
  // the accumulated interval intact internally.
  accumulator.Update(kShortBufferFrames, std::nullopt);
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // A subsequent active buffer merges into the preserved interval:
  // (480 * 0.4 + 960 * 0.7 + 480 * 0.9) / 1920 = 0.675.
  accumulator.Update(kShortBufferFrames, kThirdEffort);
  EXPECT_EQ(accumulator.latest(), kThirdEffort);
  ASSERT_TRUE(accumulator.average().has_value());
  EXPECT_DOUBLE_EQ(*accumulator.average(), kExpectedResumedAverage);
  EXPECT_EQ(accumulator.minimum(), kFirstEffort);
  EXPECT_EQ(accumulator.maximum(), kThirdEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     RecordsBoundaryEffortsZeroAndOne) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kMinEffort = 0.0;
  constexpr double kMaxEffort = 1.0;
  constexpr double kExpectedAverage = 0.5;

  // Verify the lower boundary (0.0) is recorded as a valid reading rather than
  // treated as std::nullopt.
  VoiceIsolationEffortStatsAccumulator accumulator;
  accumulator.Update(kBufferFrames, kMinEffort);
  EXPECT_EQ(accumulator.latest(), kMinEffort);
  EXPECT_EQ(accumulator.average(), kMinEffort);
  EXPECT_EQ(accumulator.minimum(), kMinEffort);
  EXPECT_EQ(accumulator.maximum(), kMinEffort);

  // Verify the upper boundary (1.0) is accepted and combines with 0.0 to give
  // an interval average of 0.5.
  accumulator.Update(kBufferFrames, kMaxEffort);
  EXPECT_EQ(accumulator.latest(), kMaxEffort);
  ASSERT_TRUE(accumulator.average().has_value());
  EXPECT_DOUBLE_EQ(*accumulator.average(), kExpectedAverage);
  EXPECT_EQ(accumulator.minimum(), kMinEffort);
  EXPECT_EQ(accumulator.maximum(), kMaxEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     AverageIsClampedWithinMinimumAndMaximum) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kConstantEffort = 0.29;
  constexpr size_t kUpperDriftBufferCount = 7u;
  constexpr size_t kLowerDriftBufferCount = 29u;

  // Summing kConstantEffort * kBufferFrames for 7 buffers drifts above
  // kConstantEffort without clamping; average() stays clamped to maximum().
  double upper_unclamped_sum = 0.0;
  VoiceIsolationEffortStatsAccumulator upper_accumulator;
  for (size_t i = 0; i < kUpperDriftBufferCount; ++i) {
    upper_unclamped_sum += kConstantEffort * static_cast<double>(kBufferFrames);
    upper_accumulator.Update(kBufferFrames, kConstantEffort);
  }
  ASSERT_GT(upper_unclamped_sum /
                static_cast<double>(kUpperDriftBufferCount * kBufferFrames),
            kConstantEffort);
  EXPECT_EQ(upper_accumulator.minimum(), kConstantEffort);
  EXPECT_EQ(upper_accumulator.maximum(), kConstantEffort);
  EXPECT_EQ(upper_accumulator.average(), kConstantEffort);

  // Summing kConstantEffort * kBufferFrames for 29 buffers drifts below
  // kConstantEffort without clamping; average() stays clamped to minimum().
  double lower_unclamped_sum = 0.0;
  VoiceIsolationEffortStatsAccumulator lower_accumulator;
  for (size_t i = 0; i < kLowerDriftBufferCount; ++i) {
    lower_unclamped_sum += kConstantEffort * static_cast<double>(kBufferFrames);
    lower_accumulator.Update(kBufferFrames, kConstantEffort);
  }
  ASSERT_LT(lower_unclamped_sum /
                static_cast<double>(kLowerDriftBufferCount * kBufferFrames),
            kConstantEffort);
  EXPECT_EQ(lower_accumulator.minimum(), kConstantEffort);
  EXPECT_EQ(lower_accumulator.maximum(), kConstantEffort);
  EXPECT_EQ(lower_accumulator.average(), kConstantEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     UpdateWithoutAudioFlowTracksPresenceWithoutModifyingInterval) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kZeroEffort = 0.0;
  constexpr double kFirstEffort = 0.4;
  constexpr double kSecondEffort = 0.8;
  constexpr double kExpectedAverage = 0.6;

  // Starting with no audio flow and a present reading reports 0.0 across all
  // getters.
  VoiceIsolationEffortStatsAccumulator accumulator;
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  EXPECT_EQ(accumulator.average(), kZeroEffort);
  EXPECT_EQ(accumulator.minimum(), kZeroEffort);
  EXPECT_EQ(accumulator.maximum(), kZeroEffort);

  // An absent reading while no audio is flowing switches all getters to
  // std::nullopt.
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/false);
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // Record active audio, then transition to no audio flow while readings remain
  // present: latest() drops to 0.0 while interval aggregates stay unchanged.
  accumulator.Update(kBufferFrames, kFirstEffort);
  accumulator.Update(kBufferFrames, kSecondEffort);
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  ASSERT_TRUE(accumulator.average().has_value());
  EXPECT_DOUBLE_EQ(*accumulator.average(), kExpectedAverage);
  EXPECT_EQ(accumulator.minimum(), kFirstEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // Losing effort measurement during no-flow masks all getters to std::nullopt.
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/false);
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // Regaining effort measurement during no-flow restores latest() to 0.0 along
  // with the preserved interval aggregates.
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  ASSERT_TRUE(accumulator.average().has_value());
  EXPECT_DOUBLE_EQ(*accumulator.average(), kExpectedAverage);
  EXPECT_EQ(accumulator.minimum(), kFirstEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // Resetting while no audio is flowing collapses the interval aggregates to
  // latest() (0.0).
  accumulator.Reset();
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  EXPECT_EQ(accumulator.average(), kZeroEffort);
  EXPECT_EQ(accumulator.minimum(), kZeroEffort);
  EXPECT_EQ(accumulator.maximum(), kZeroEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     UpdateWithoutAudioFlowAfterActiveResetPreservesResetEffort) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kZeroEffort = 0.0;
  constexpr double kFirstEffort = 0.4;
  constexpr double kSecondEffort = 0.8;
  constexpr double kResumedEffort = 0.5;

  // Record active audio and reset while active; all getters report
  // kSecondEffort.
  VoiceIsolationEffortStatsAccumulator accumulator;
  accumulator.Update(kBufferFrames, kFirstEffort);
  accumulator.Update(kBufferFrames, kSecondEffort);
  accumulator.Reset();
  EXPECT_EQ(accumulator.latest(), kSecondEffort);
  EXPECT_EQ(accumulator.average(), kSecondEffort);
  EXPECT_EQ(accumulator.minimum(), kSecondEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // Transitioning to no audio flow immediately after Reset() updates latest()
  // to 0.0 without overwriting the reset-time interval aggregates.
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  EXPECT_EQ(accumulator.average(), kSecondEffort);
  EXPECT_EQ(accumulator.minimum(), kSecondEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // Losing effort measurement while no audio is flowing masks all getters to
  // std::nullopt.
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/false);
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // Regaining effort measurement while no audio is flowing restores latest() to
  // 0.0 and reveals the preserved reset-time aggregates.
  accumulator.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  EXPECT_EQ(accumulator.average(), kSecondEffort);
  EXPECT_EQ(accumulator.minimum(), kSecondEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // Calling Reset() while no audio is flowing collapses the aggregates to 0.0.
  accumulator.Reset();
  EXPECT_EQ(accumulator.latest(), kZeroEffort);
  EXPECT_EQ(accumulator.average(), kZeroEffort);
  EXPECT_EQ(accumulator.minimum(), kZeroEffort);
  EXPECT_EQ(accumulator.maximum(), kZeroEffort);

  // Subsequent active audio starts a fresh interval without carrying over 0.0
  // or the earlier reset-time effort.
  accumulator.Update(kBufferFrames, kResumedEffort);
  EXPECT_EQ(accumulator.latest(), kResumedEffort);
  EXPECT_EQ(accumulator.average(), kResumedEffort);
  EXPECT_EQ(accumulator.minimum(), kResumedEffort);
  EXPECT_EQ(accumulator.maximum(), kResumedEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     AbsorbMergesIntervalsAndResetsSource) {
  constexpr size_t kShortBufferFrames = 480u;
  constexpr size_t kLongBufferFrames = 960u;
  constexpr double kFirstEffort = 0.25;
  constexpr double kSecondEffort = 0.75;
  constexpr double kThirdEffort = 0.5;
  constexpr double kExpectedMergedAverage = 0.5625;

  // Transfer an initial short buffer, then merge a longer buffer and a second
  // short buffer into the same destination interval:
  // (480 * 0.25 + 960 * 0.75 + 480 * 0.5) / 1920 = 0.5625.
  VoiceIsolationEffortStatsAccumulator source;
  VoiceIsolationEffortStatsAccumulator destination;

  source.Update(kShortBufferFrames, kFirstEffort);
  destination.Absorb(source);

  source.Update(kLongBufferFrames, kSecondEffort);
  source.Update(kShortBufferFrames, kThirdEffort);
  destination.Absorb(source);

  EXPECT_EQ(destination.latest(), kThirdEffort);
  ASSERT_TRUE(destination.average().has_value());
  EXPECT_DOUBLE_EQ(*destination.average(), kExpectedMergedAverage);
  EXPECT_EQ(destination.minimum(), kFirstEffort);
  EXPECT_EQ(destination.maximum(), kSecondEffort);

  // After Absorb(), source's interval is reset to its latest reading.
  EXPECT_EQ(source.latest(), kThirdEffort);
  EXPECT_EQ(source.average(), kThirdEffort);
  EXPECT_EQ(source.minimum(), kThirdEffort);
  EXPECT_EQ(source.maximum(), kThirdEffort);

  // Re-absorbing the drained source leaves destination unchanged.
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), kThirdEffort);
  ASSERT_TRUE(destination.average().has_value());
  EXPECT_DOUBLE_EQ(*destination.average(), kExpectedMergedAverage);
  EXPECT_EQ(destination.minimum(), kFirstEffort);
  EXPECT_EQ(destination.maximum(), kSecondEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     AbsorbWithoutAudioFlowUpdatesLatestWithoutModifyingInterval) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kZeroEffort = 0.0;
  constexpr double kFirstEffort = 0.4;
  constexpr double kSecondEffort = 0.8;
  constexpr double kExpectedAverage = 0.6;

  // Absorbing a no-flow presence update into an empty destination reports 0.0
  // across all getters.
  VoiceIsolationEffortStatsAccumulator source;
  VoiceIsolationEffortStatsAccumulator destination;
  source.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), kZeroEffort);
  EXPECT_EQ(destination.average(), kZeroEffort);
  EXPECT_EQ(destination.minimum(), kZeroEffort);
  EXPECT_EQ(destination.maximum(), kZeroEffort);

  // Populate destination with active audio, then absorb a no-flow update:
  // latest() becomes 0.0 while destination's interval stays intact.
  source.Update(kBufferFrames, kFirstEffort);
  destination.Absorb(source);
  source.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), kZeroEffort);
  EXPECT_EQ(destination.average(), kFirstEffort);
  EXPECT_EQ(destination.minimum(), kFirstEffort);
  EXPECT_EQ(destination.maximum(), kFirstEffort);

  // Absorbing a no-flow unmeasured update masks destination to std::nullopt
  // without discarding its interval.
  source.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/false);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), std::nullopt);
  EXPECT_EQ(destination.average(), std::nullopt);
  EXPECT_EQ(destination.minimum(), std::nullopt);
  EXPECT_EQ(destination.maximum(), std::nullopt);

  // Resuming active audio merges into the preserved interval.
  source.Update(kBufferFrames, kSecondEffort);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), kSecondEffort);
  ASSERT_TRUE(destination.average().has_value());
  EXPECT_DOUBLE_EQ(*destination.average(), kExpectedAverage);
  EXPECT_EQ(destination.minimum(), kFirstEffort);
  EXPECT_EQ(destination.maximum(), kSecondEffort);

  // Resetting destination while active and then absorbing a no-flow update
  // preserves destination's reset-time effort (kSecondEffort).
  destination.Reset();
  source.UpdateWithoutAudioFlow(/*has_voice_isolation_effort=*/true);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), kZeroEffort);
  EXPECT_EQ(destination.average(), kSecondEffort);
  EXPECT_EQ(destination.minimum(), kSecondEffort);
  EXPECT_EQ(destination.maximum(), kSecondEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     AbsorbNulloptMasksGettersAndPreservesInterval) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kFirstEffort = 0.4;
  constexpr double kSecondEffort = 0.8;
  constexpr double kExpectedAverage = 0.6;

  // Populate the destination via Absorb().
  VoiceIsolationEffortStatsAccumulator source;
  VoiceIsolationEffortStatsAccumulator destination;
  source.Update(kBufferFrames, kFirstEffort);
  destination.Absorb(source);

  // Absorbing a std::nullopt update masks all destination getters while
  // keeping the earlier interval history internally.
  source.Update(kBufferFrames, std::nullopt);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), std::nullopt);
  EXPECT_EQ(destination.average(), std::nullopt);
  EXPECT_EQ(destination.minimum(), std::nullopt);
  EXPECT_EQ(destination.maximum(), std::nullopt);

  // Absorbing a subsequent active reading merges into the preserved interval.
  source.Update(kBufferFrames, kSecondEffort);
  destination.Absorb(source);
  EXPECT_EQ(destination.latest(), kSecondEffort);
  ASSERT_TRUE(destination.average().has_value());
  EXPECT_DOUBLE_EQ(*destination.average(), kExpectedAverage);
  EXPECT_EQ(destination.minimum(), kFirstEffort);
  EXPECT_EQ(destination.maximum(), kSecondEffort);
}

TEST(VoiceIsolationEffortStatsAccumulatorTest,
     ResetCollapsesIntervalToLatestEffortAndClearsStoredHistory) {
  constexpr size_t kBufferFrames = 480u;
  constexpr double kFirstEffort = 0.25;
  constexpr double kSecondEffort = 0.75;
  constexpr double kPostActiveResetEffort = 0.5;
  constexpr double kPostNullResetEffort = 0.6;

  // Record two readings and reset; interval state clears while getters report
  // the reset-time effort reading.
  VoiceIsolationEffortStatsAccumulator accumulator;
  accumulator.Update(kBufferFrames, kFirstEffort);
  accumulator.Update(kBufferFrames, kSecondEffort);

  accumulator.Reset();
  EXPECT_EQ(accumulator.latest(), kSecondEffort);
  EXPECT_EQ(accumulator.average(), kSecondEffort);
  EXPECT_EQ(accumulator.minimum(), kSecondEffort);
  EXPECT_EQ(accumulator.maximum(), kSecondEffort);

  // Verify the next active buffer starts a fresh interval without carrying over
  // kFirstEffort or kSecondEffort.
  accumulator.Update(kBufferFrames, kPostActiveResetEffort);
  EXPECT_EQ(accumulator.latest(), kPostActiveResetEffort);
  EXPECT_EQ(accumulator.average(), kPostActiveResetEffort);
  EXPECT_EQ(accumulator.minimum(), kPostActiveResetEffort);
  EXPECT_EQ(accumulator.maximum(), kPostActiveResetEffort);

  // Resetting while the latest effort is std::nullopt clears any preserved
  // interval history while keeping all getters at std::nullopt.
  accumulator.Update(kBufferFrames, kFirstEffort);
  accumulator.Update(kBufferFrames, std::nullopt);
  accumulator.Reset();
  EXPECT_EQ(accumulator.latest(), std::nullopt);
  EXPECT_EQ(accumulator.average(), std::nullopt);
  EXPECT_EQ(accumulator.minimum(), std::nullopt);
  EXPECT_EQ(accumulator.maximum(), std::nullopt);

  // Verify the next active buffer starts a fresh interval without prior values.
  accumulator.Update(kBufferFrames, kPostNullResetEffort);
  EXPECT_EQ(accumulator.latest(), kPostNullResetEffort);
  EXPECT_EQ(accumulator.average(), kPostNullResetEffort);
  EXPECT_EQ(accumulator.minimum(), kPostNullResetEffort);
  EXPECT_EQ(accumulator.maximum(), kPostNullResetEffort);
}

}  // namespace blink
