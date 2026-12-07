// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIASTREAM_MEDIA_TIMESTAMP_CLAMPER_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIASTREAM_MEDIA_TIMESTAMP_CLAMPER_H_

#include "base/time/time.h"
#include "third_party/blink/renderer/modules/modules_export.h"

namespace blink {

// Pre-initializes both static TimeClampers (Performance's and the dedicated
// media clamper) off real-time threads.
MODULES_EXPORT void WarmUpMediaTimeClampers();

// Coarsens a trusted browser/OS clock timestamp using Performance's
// TimeClamper, returning a base::TimeDelta.
MODULES_EXPORT base::TimeDelta ClampPerformanceTimeResolutionAsTimeDelta(
    base::TimeDelta time,
    bool cross_origin_isolated_capability);

// Coarsens a page- or peer-controlled timestamp using the dedicated media
// TimeClamper.
MODULES_EXPORT base::TimeDelta ClampMediaTimeResolutionAsTimeDelta(
    base::TimeDelta time,
    bool cross_origin_isolated_capability);

// Coarsens `media_monotonic_time` with the dedicated media clamper, relative to
// `time_origin` coarsened with Performance's clamper. Returns zero if either
// input is null.
MODULES_EXPORT base::TimeDelta MediaMonotonicTimeToRelativeTimeDelta(
    base::TimeTicks time_origin,
    base::TimeTicks media_monotonic_time,
    bool cross_origin_isolated_capability);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIASTREAM_MEDIA_TIMESTAMP_CLAMPER_H_
