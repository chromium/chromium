// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/video_playback_metrics.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {

namespace {

class VideoPlaybackMetricsTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
  VideoPlaybackMetrics metrics_;
};

// PlayingSecondsByConcurrentCount accumulates elapsed seconds per concurrency
// level across multiple visible tabs and ignores duplicate pushes or unknown
// token clears.
TEST_F(VideoPlaybackMetricsTest, RecordsSecondsAcrossSingleAndConcurrentTabs) {
  const WebContents::UniqueToken wc1;
  const WebContents::UniqueToken wc2;
  const WebContents::UniqueToken unknown_wc;

  // Clearing an untracked WebContents is a no-op.
  metrics_.UpdateWebContentsState(unknown_wc, 0);
  EXPECT_EQ(metrics_.current_total_for_testing(), 0u);

  // One video playing for 10s (with a duplicate push in the middle).
  metrics_.UpdateWebContentsState(wc1, 1);
  task_environment_.AdvanceClock(base::Seconds(4));
  metrics_.UpdateWebContentsState(wc1, 1);
  task_environment_.AdvanceClock(base::Seconds(6));

  // Second video starts on wc1 (total=2) for 7s, then wc2 adds a third video
  // (total=3) for 3s, then wc1 drops to 1 (total=2) for 5s.
  metrics_.UpdateWebContentsState(wc1, 2);
  task_environment_.AdvanceClock(base::Seconds(7));
  metrics_.UpdateWebContentsState(wc2, 1);
  task_environment_.AdvanceClock(base::Seconds(3));
  metrics_.UpdateWebContentsState(wc1, 1);
  task_environment_.AdvanceClock(base::Seconds(5));

  // Stop both tabs to flush all remaining time.
  metrics_.UpdateWebContentsState(wc2, 0);
  metrics_.UpdateWebContentsState(wc1, 0);
  EXPECT_EQ(metrics_.current_total_for_testing(), 0u);

  EXPECT_THAT(histogram_tester_.GetAllSamples(
                  "Media.Video.PlayingSecondsByConcurrentCount"),
              testing::ElementsAre(base::Bucket(1, 10), base::Bucket(2, 12),
                                   base::Bucket(3, 3)));
}

// PlayingSecondsByConcurrentCount carries sub-second remainders across
// transitions, distinguishes exact bucket 9 from overflow bucket 10, and clamps
// counts above 10 (e.g. 10 -> 12) into bucket 10.
TEST_F(VideoPlaybackMetricsTest,
       CarriesSubSecondRemaindersAndClampsOverflowBucket) {
  const WebContents::UniqueToken wc1;
  const WebContents::UniqueToken wc2;

  // 3 videos for 2.6s: records 2s in bucket 3 and keeps 0.6s remainder.
  metrics_.UpdateWebContentsState(wc1, 3);
  task_environment_.AdvanceClock(base::Milliseconds(2600));

  // 9 videos for 2s: lands in exact bucket 9 (not overflow bucket 10).
  metrics_.UpdateWebContentsState(wc2, 6);
  task_environment_.AdvanceClock(base::Seconds(2));

  // 10 videos for 3s, then 12 videos for 4s: both clamp into bucket 10.
  metrics_.UpdateWebContentsState(wc2, 7);
  task_environment_.AdvanceClock(base::Seconds(3));
  metrics_.UpdateWebContentsState(wc2, 9);
  task_environment_.AdvanceClock(base::Seconds(4));

  // Back to 3 videos for 0.6s: combined with the 0.6s remainder, adds 1s to
  // bucket 3 (total 3s).
  metrics_.UpdateWebContentsState(wc2, 0);
  task_environment_.AdvanceClock(base::Milliseconds(600));
  metrics_.UpdateWebContentsState(wc1, 0);

  EXPECT_THAT(histogram_tester_.GetAllSamples(
                  "Media.Video.PlayingSecondsByConcurrentCount"),
              testing::ElementsAre(base::Bucket(3, 3), base::Bucket(9, 2),
                                   base::Bucket(10, 7)));
}

// LiveTicks excludes system suspend time so sleep intervals do not inflate
// recorded playback seconds.
TEST_F(VideoPlaybackMetricsTest, ExcludesSystemSuspendTime) {
  const WebContents::UniqueToken wc1;

  metrics_.UpdateWebContentsState(wc1, 2);
  task_environment_.AdvanceClock(base::Seconds(4));
  task_environment_.SuspendedAdvanceClock(base::Seconds(30));
  task_environment_.AdvanceClock(base::Seconds(1));
  metrics_.UpdateWebContentsState(wc1, 0);

  EXPECT_THAT(histogram_tester_.GetAllSamples(
                  "Media.Video.PlayingSecondsByConcurrentCount"),
              testing::ElementsAre(base::Bucket(2, 5)));
}

}  // namespace

}  // namespace content
