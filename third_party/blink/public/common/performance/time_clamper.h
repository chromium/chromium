// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_PERFORMANCE_TIME_CLAMPER_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_PERFORMANCE_TIME_CLAMPER_H_

#include <stdint.h>

#include <type_traits>

#include "base/time/time.h"
#include "third_party/blink/public/common/common_export.h"

namespace blink {

class BLINK_COMMON_EXPORT TimeClamper {
 public:
  static constexpr int kCoarseResolutionMicroseconds = 100;
  static constexpr int kFineResolutionMicroseconds = 5;

  TimeClamper();
  TimeClamper(const TimeClamper&) = delete;
  TimeClamper& operator=(const TimeClamper&) = delete;

  // Deterministically clamp the time value |time_microseconds| to a fixed
  // interval to prevent timing attacks. See
  // http://www.w3.org/TR/hr-time-2/#privacy-security.
  //
  // For each clamped time interval, we compute a pseudorandom transition
  // threshold. The returned time will either be the start of that interval or
  // the next one depending on which side of the threshold |time_microseconds|
  // is.
  base::TimeDelta ClampTimeResolution(
      base::TimeDelta time,
      bool cross_origin_isolated_capability) const;

 private:
  inline double ThresholdFor(int64_t clamped_time, int resolution) const;
  static inline double ToDouble(uint64_t value);
  static inline uint64_t MurmurHash3(uint64_t value);

  const uint64_t secret_;
};

// Ensure that static TimeClamper instances are trivially destructible,
// to simplify usage of static instances, e.g., static TimeClamper time_clamper;
static_assert(std::is_trivially_destructible<TimeClamper>::value);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_PERFORMANCE_TIME_CLAMPER_H_
