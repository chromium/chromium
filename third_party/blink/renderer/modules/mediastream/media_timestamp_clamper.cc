// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/media_timestamp_clamper.h"

#include <cstdint>

#include "base/numerics/safe_conversions.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {

namespace {

const TimeClamper& GetMediaTimeClamper() {
  static const TimeClamper clamper;
  return clamper;
}

}  // namespace

void WarmUpMediaTimeClampers() {
  GetMediaTimeClamper();
  Performance::ClampTimeResolution(base::TimeDelta(),
                                   /*cross_origin_isolated_capability=*/false);
}

base::TimeDelta ClampPerformanceTimeResolutionAsTimeDelta(
    base::TimeDelta time,
    bool cross_origin_isolated_capability) {
  const double clamped_ms =
      Performance::ClampTimeResolution(time, cross_origin_isolated_capability);
  // Since `clamped_ms` is a double, use base::Microseconds/ClampRound to avoid
  // losing accuracy.
  return base::Microseconds(base::ClampRound<int64_t>(
      clamped_ms * base::Time::kMicrosecondsPerMillisecond));
}

base::TimeDelta ClampMediaTimeResolutionAsTimeDelta(
    base::TimeDelta time,
    bool cross_origin_isolated_capability) {
  return GetMediaTimeClamper().ClampTimeResolution(
      time, cross_origin_isolated_capability);
}

base::TimeDelta MediaMonotonicTimeToRelativeTimeDelta(
    base::TimeTicks time_origin,
    base::TimeTicks media_monotonic_time,
    bool cross_origin_isolated_capability) {
  // Avoid exposing raw platform timestamps.
  if (media_monotonic_time.is_null() || time_origin.is_null()) {
    return base::TimeDelta();
  }
  return ClampMediaTimeResolutionAsTimeDelta(
             media_monotonic_time.since_origin(),
             cross_origin_isolated_capability) -
         ClampPerformanceTimeResolutionAsTimeDelta(
             time_origin.since_origin(), cross_origin_isolated_capability);
}

}  // namespace blink
