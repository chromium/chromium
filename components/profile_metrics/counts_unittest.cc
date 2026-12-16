// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/profile_metrics/counts.h"

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace profile_metrics {

// Tests the duration of each activity threshold.
TEST(ProfileMetricsCountsTest, GetProfileActivityThresholdDuration) {
  EXPECT_EQ(base::Days(1), GetProfileActivityThresholdDuration(
                               ProfileActivityThreshold::kDuration1Day));
  EXPECT_EQ(base::Days(7), GetProfileActivityThresholdDuration(
                               ProfileActivityThreshold::kDuration7Days));
  EXPECT_EQ(base::Days(28), GetProfileActivityThresholdDuration(
                                ProfileActivityThreshold::kDuration28Days));
}

}  // namespace profile_metrics
