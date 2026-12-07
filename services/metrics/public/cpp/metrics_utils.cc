// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/metrics/public/cpp/metrics_utils.h"

#include <cmath>

#include "base/check_op.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"

namespace ukm {

int64_t GetExponentialBucketMin(int64_t sample, double bucket_spacing) {
  DCHECK_GT(bucket_spacing, 1.0);
  if (sample <= 0) {
    return 0;
  }
  // This is similar to the bucketing methodology used in histograms, but
  // instead of iteratively calculating each bucket, this calculates the lower
  // end of the specific bucket for network and cached bytes.
  //
  // `sample` is rounded when it is converted to `double`, so a sample close to
  // the `int64_t` max can land in a bucket whose lower end is 2^63.
  // `base::ClampCeil()` saturates that to the `int64_t` max.
  return base::ClampCeil<int64_t>(std::pow(
      bucket_spacing, std::floor(std::log(sample) / std::log(bucket_spacing))));
}

int64_t GetExponentialBucketMinForUserTiming(int64_t sample) {
  return GetExponentialBucketMin(sample, 2.0);
}

int64_t GetExponentialBucketMinForFineUserTiming(int64_t sample) {
  return GetExponentialBucketMin(sample, 1.3);
}

int64_t GetExponentialBucketMinForCounts1000(int64_t sample) {
  return GetExponentialBucketMin(sample, 1.15);
}

int64_t GetExponentialBucketMinForBytes(int64_t sample) {
  return GetExponentialBucketMin(sample, 1.3);
}

int64_t GetExponentialBucketMinForBytesUnder1KB(int64_t sample) {
  return GetExponentialBucketMin(sample, 1.15);
}

int64_t GetLinearBucketMin(int64_t sample, int32_t bucket_size) {
  DCHECK_GT(bucket_size, 0);
  // Round down to the nearest multiple of |bucket_size| (for negative samples,
  // this rounds away from zero).
  int64_t remainder = sample % bucket_size;
  if (remainder < 0) {
    remainder += bucket_size;
  }
  // The lower end of the bucket is not representable for samples that are less
  // than `bucket_size` above the `int64_t` min, so the subtraction saturates.
  return base::ClampSub(sample, remainder);
}

int64_t GetLinearBucketMin(double sample, int32_t bucket_size) {
  // `base::ClampFloor()` maps NaN to 0 and saturates samples that are outside
  // of the `int64_t` range.
  return GetLinearBucketMin(base::ClampFloor<int64_t>(sample), bucket_size);
}

int64_t METRICS_EXPORT GetSemanticBucketMinForDurationTiming(int64_t sample) {
  if (sample <= 0) {
    return 0;
  }
  const int64_t kMillisecondsPerMinute = 60 * 1000;
  const int64_t kMillisecondsPerTenMinutes = 10 * kMillisecondsPerMinute;
  const int64_t kMillisecondsPerHour = 60 * kMillisecondsPerMinute;
  const int64_t kMillisecondsPerDay = 24 * kMillisecondsPerHour;
  int64_t modulus = 1;
  // If |sample| is a duration longer than a day, then use exponential bucketing
  // by number of days.
  // Algorithm is: convert ms to days, rounded down. Exponentially bucket.
  // Convert back to milliseconds, return sample.
  if (sample > kMillisecondsPerDay) {
    sample = sample / kMillisecondsPerDay;
    sample = GetExponentialBucketMinForUserTiming(sample);
    return sample * kMillisecondsPerDay;
  }

  if (sample > kMillisecondsPerHour) {
    modulus = kMillisecondsPerHour;
  } else if (sample > kMillisecondsPerTenMinutes) {
    modulus = kMillisecondsPerTenMinutes;
  } else if (sample > kMillisecondsPerMinute) {
    modulus = kMillisecondsPerMinute;
  } else if (sample > 20000) {  // Above 20s, 10s granularity
    modulus = 10000;
  } else if (sample > 5000) {  // Above 5s, 1s granularity
    modulus = 1000;
  } else if (sample > 100) {  // Above 100ms, 100ms granularity
    modulus = 100;
  } else if (sample > 10) {  // Above 10ms, 10ms granularity
    modulus = 10;
  }
  return sample - (sample % modulus);
}

}  // namespace ukm
