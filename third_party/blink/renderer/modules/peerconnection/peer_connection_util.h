// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_PEER_CONNECTION_UTIL_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_PEER_CONNECTION_UTIL_H_

#include <stdint.h>

#include "base/feature_list.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "third_party/blink/renderer/core/dom/dom_high_res_time_stamp.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

// Kill switch for coarsening encoded frame timestamps with the dedicated media
// `TimeClamper`.
MODULES_EXPORT BASE_DECLARE_FEATURE(
    kRTCEncodedFrameDedicatedMediaTimestampClamper);

// Kill switch for coarsening the time origin with Performance's `TimeClamper`
// in `RTCEncodedFrameTimestampToCaptureTime()`.
MODULES_EXPORT BASE_DECLARE_FEATURE(kRTCEncodedFrameCoarsenTimeOrigin);

// This structure represents a capture time as a timestamp together with the
// type of clock from where there timestamp comes.
// Different sources of frames use different clocks (e.g., monotonic pausable
// vs. adjustable wall clock), with different epochs (e.g., Unix, NTP,
// system startup).
struct CaptureTimeInfo {
  enum class ClockType {
    // The timestamp uses a monotonic base::TimeTicks clock and is relative to
    // the same platform-dependent epoch as base::TimeTicks::Now().
    kTimeTicks,

    // The timestamp uses a real-world clock and is relative to the NTP epoch
    // (1900-01-01). Commonly used by incoming frames using the the
    // abs-capture-time RTP Header extension.
    kNtpRealClock
  };

  base::TimeDelta capture_time;
  ClockType clock_type;
};

// Returns a DOMHighResTimeStamp relative to Performance.timeOrigin, coarsened
// with the same clamper as `performance.now()`. Use this only for trusted
// clock readings (e.g. `base::TimeTicks::Now()` or a packet receive time). For
// a timestamp that a page or peer can choose, use
// `RTCEncodedFrameTimestampFromCaptureTimeInfo()`.
MODULES_EXPORT DOMHighResTimeStamp RTCTimeStampFromTimeTicks(ExecutionContext*,
                                                             base::TimeTicks);

// Returns a DOMHighResTimeStamp relative to Performance.timeOrigin for an
// encoded frame capture time. Capture times can be chosen by a page or peer,
// so they are coarsened with the dedicated media clamper and do not share
// clamping state with `performance.now()`.
MODULES_EXPORT DOMHighResTimeStamp
RTCEncodedFrameTimestampFromCaptureTimeInfo(ExecutionContext*, CaptureTimeInfo);

// Converts a DOMHighResTimeStamp relative to Performance.timeOrigin to a
// base::TimeDelta representing the time elapsed since the epoch associated
// with the given clock type.
MODULES_EXPORT base::TimeDelta RTCEncodedFrameTimestampToCaptureTime(
    ExecutionContext*,
    DOMHighResTimeStamp,
    CaptureTimeInfo::ClockType);

// Returns a DOMHighResTimeStamp equivalent to the given delta.
MODULES_EXPORT DOMHighResTimeStamp
CalculateRTCEncodedFrameTimeDelta(ExecutionContext*, base::TimeDelta);

// These functions convert between an audio level in -dBov and a linear double
// value in the [0.0-1.0] range. The dBov audio level is in the [0,127] range
// as defined in RFC 6464.
MODULES_EXPORT double ToLinearAudioLevel(uint8_t audio_level_dbov);
MODULES_EXPORT uint8_t FromLinearAudioLevel(double linear_audio_level);

// Matches WebRTC's IsLegalRsidName() (RFC 8852: alphanumeric, <= 16 chars),
// which Chromium also applies to rids in addTransceiver()/setParameters().
// This is stricter than the RFC 8851 §10 ABNF the spec cites; the difference
// is only the error name (TypeError vs NotFoundError) for rids that could
// never have been negotiated.
MODULES_EXPORT bool IsValidRid(const String& rid);

// Posts a main-thread cleanup task to the frame's `main_task_runner` (keeping
// ordering with other frame tasks), falling back to the main thread's default
// task runner if the frame (e.g., an iframe) was removed and its task queue
// shut down. Takes a factory because a failed post consumes the closure.
// Returns true if the task was posted.
template <typename MakeTask>
bool PostCrossThreadTaskToMainThreadWithFallback(
    base::SingleThreadTaskRunner& main_task_runner,
    const base::Location& from_here,
    const MakeTask& make_task) {
  if (PostCrossThreadTask(main_task_runner, from_here, make_task())) {
    return true;
  }
  if (scoped_refptr<base::SingleThreadTaskRunner> main_thread_default =
          base::SingleThreadTaskRunner::TryGetMainThreadDefault();
      main_thread_default && main_thread_default.get() != &main_task_runner) {
    return PostCrossThreadTask(*main_thread_default, from_here, make_task());
  }
  return false;
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_PEER_CONNECTION_UTIL_H_
