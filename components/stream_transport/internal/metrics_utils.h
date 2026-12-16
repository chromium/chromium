// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_METRICS_UTILS_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_METRICS_UTILS_H_

#include <cstddef>
#include <optional>
#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "components/stream_transport/public/common.h"

namespace stream_transport {

// Maps a PayloadType to its corresponding histogram variant name suffix.
// LINT.IfChange(PayloadTypeToMetricSuffix)
inline std::string_view PayloadTypeToMetricSuffix(PayloadType payload_type) {
  switch (payload_type) {
    case PayloadType::kControl:
      return "Control";
    case PayloadType::kExperimentalTriggering:
      return "ExperimentalTriggering";
    case PayloadType::kActuation:
      return "Actuation";
    case PayloadType::kTaskIngress:
      return "TaskIngress";
    case PayloadType::kProbe:
      return "Probe";
    case PayloadType::kUnspecified:
      NOTREACHED();
  }
  NOTREACHED();
}
// LINT.ThenChange(
//     //components/stream_transport/public/common.h:PayloadType,
//     //tools/metrics/histograms/metadata/stream_transport/histograms.xml:StreamTransportPayloadType
// )

// Why a downstream typed payload was discarded before handler delivery.
// LINT.IfChange(DownstreamPayloadDropReason)
enum class DownstreamPayloadDropReason {
  // The wire enum was UNSPECIFIED or an unknown payload type.
  kUnknownType = 0,
  // `Any.type_url` did not match the expected URL for `payload_type`.
  kTypeUrlMismatch = 1,
  // Nothing registered a factory for this payload type. This is the steady
  // state when the owning feature is disabled.
  kNoHandler = 2,
  // A handler exists in principle, and the payload could not be delivered: the
  // channel was gone, the session had been destroyed, or the factory declined
  // to build a handler. Unlike `kNoHandler`, this is always unexpected.
  kDispatchFailed = 3,
  kMaxValue = kDispatchFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/stream_transport/enums.xml:StreamTransportPayloadDropReason)

inline void RecordDownstreamPayloadDropped(DownstreamPayloadDropReason reason) {
  base::UmaHistogramEnumeration("StreamTransport.Downstream.PayloadDropped",
                                reason);
}

// Command variant of a downstream control payload delivered to
// `ControlTransportHandler::OnMessage()`. Values 1-6 and 8-9 mirror the
// `ControlCommand` proto oneof field numbers (value 7 is assigned on the
// server), with `kUnspecified` used for unset, unrecognized, or unparsable
// payloads. These values are persisted to logs. Entries should not be
// renumbered and numeric values should never be reused.
//
// LINT.IfChange(DownstreamControlCommand)
enum class DownstreamControlCommand {
  kUnspecified = 0,
  kCloseChannel = 1,
  kCloseSession = 2,
  kStartSession = 3,
  kStartSessionAck = 4,
  kResendUpstream = 5,
  kUpstreamUnavailable = 6,
  // Value 7 is assigned on the server.
  kReconnectSession = 8,
  kReconnectSessionAck = 9,
  kMaxValue = kReconnectSessionAck,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/stream_transport/enums.xml:StreamTransportDownstreamControlCommand)

inline void RecordDownstreamControlCommand(DownstreamControlCommand command) {
  base::UmaHistogramEnumeration("StreamTransport.Downstream.ControlCommand",
                                command);
}

inline void RecordInitIngressSource(InitIngressSource ingress_source) {
  base::UmaHistogramEnumeration("StreamTransport.InitIngressSource",
                                ingress_source);
}

// Why an upstream envelope was removed from `UpstreamReplayBuffer` (due to
// caps, age, or server acknowledgment via `AckThrough()`) or rejected on insert
// because it exceeded a cap. These values are persisted to logs. Entries should
// not be renumbered and numeric values should never be reused.
//
// LINT.IfChange(UpstreamReplayEvictionReason)
enum class UpstreamReplayEvictionReason {
  kCountCap = 0,
  kByteCap = 1,
  kAge = 2,
  kOversized = 3,
  kAcked = 4,
  kMaxValue = kAcked,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/stream_transport/enums.xml:StreamTransportUpstreamReplayEvictionReason)

inline void RecordUpstreamReplayEviction(UpstreamReplayEvictionReason reason) {
  base::UmaHistogramEnumeration("StreamTransport.UpstreamReplay.EvictionReason",
                                reason);
}

inline void RecordUpstreamReplayBufferSize(size_t entries, size_t bytes) {
  base::UmaHistogramCounts1000("StreamTransport.UpstreamReplay.BufferEntries",
                               base::saturated_cast<int>(entries));
  base::UmaHistogramCounts10M("StreamTransport.UpstreamReplay.BufferBytes",
                              base::saturated_cast<int>(bytes));
}

// Type of item dispatched in response to a downstream `ResendUpstream` command.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(UpstreamReplayItemType)
enum class UpstreamReplayItemType {
  kResend = 0,
  kTombstone = 1,
  kMaxValue = kTombstone,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/stream_transport/enums.xml:StreamTransportUpstreamReplayItemType)

inline void RecordUpstreamReplayItemDispatched(UpstreamReplayItemType type) {
  base::UmaHistogramEnumeration("StreamTransport.UpstreamReplay.DispatchedItem",
                                type);
}

// Reason attached to a dispatched `ControlCommand.upstream_unavailable`
// tombstone. Values mirror `ControlCommand::UpstreamUnavailable::Reason`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(UpstreamReplayTombstoneReason)
enum class UpstreamReplayTombstoneReason {
  kUnspecified = 0,
  kEvicted = 1,
  kOversized = 2,
  kNotBuffered = 3,
  kReplayDisabled = 4,
  kMaxValue = kReplayDisabled,
};
// LINT.ThenChange(
//     //components/stream_transport/internal/proto/transport_messages.proto,
//     //tools/metrics/histograms/metadata/stream_transport/enums.xml:StreamTransportUpstreamReplayTombstoneReason
// )

inline void RecordUpstreamReplayTombstoneReason(
    UpstreamReplayTombstoneReason reason) {
  base::UmaHistogramEnumeration(
      "StreamTransport.UpstreamReplay.TombstoneReason", reason);
}

inline void RecordUpstreamReplayRequestCounts(size_t resends,
                                              size_t tombstones) {
  base::UmaHistogramCounts1000(
      "StreamTransport.UpstreamReplay.ResendsPerRequest",
      base::saturated_cast<int>(resends));
  base::UmaHistogramCounts1000(
      "StreamTransport.UpstreamReplay.TombstonesPerRequest",
      base::saturated_cast<int>(tombstones));
}

inline void RecordUpstreamReplayResendQueueTruncated(bool truncated) {
  base::UmaHistogramBoolean(
      "StreamTransport.UpstreamReplay.ResendQueueTruncated", truncated);
}

inline void RecordUpstreamReplayResendHttpStatus(int http_status_code) {
  if (http_status_code > 0) {
    base::UmaHistogramSparse("StreamTransport.UpstreamReplay.ResendHttpStatus",
                             http_status_code);
  }
}

// Tracks and records telemetry metrics for an in-flight upstream request.
class UpstreamRequestLog {
 public:
  explicit UpstreamRequestLog(PayloadType payload_type)
      : histogram_suffix_(PayloadTypeToMetricSuffix(payload_type)),
        start_time_(base::TimeTicks::Now()) {}
  ~UpstreamRequestLog() = default;

  UpstreamRequestLog(UpstreamRequestLog&&) = default;
  UpstreamRequestLog& operator=(UpstreamRequestLog&&) = default;

  UpstreamRequestLog(const UpstreamRequestLog&) = delete;
  UpstreamRequestLog& operator=(const UpstreamRequestLog&) = delete;

  void RecordPayloadSize(size_t size_bytes) const {
    base::UmaHistogramCounts10M(
        base::StrCat(
            {"StreamTransport.Upstream.PayloadSize.", histogram_suffix_}),
        size_bytes);
  }

  void RecordResponse(std::optional<int> http_status_code) const {
    base::TimeDelta latency = base::TimeTicks::Now() - start_time_;
    base::UmaHistogramMediumTimes(
        base::StrCat(
            {"StreamTransport.Upstream.UploadLatency.", histogram_suffix_}),
        latency);

    if (http_status_code.has_value()) {
      base::UmaHistogramSparse("StreamTransport.Upstream.HttpStatus",
                               *http_status_code);
    }
  }

 private:
  std::string_view histogram_suffix_;
  base::TimeTicks start_time_;
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_METRICS_UTILS_H_
