// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_mojom_traits.h"

#include <optional>

#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "mojo/public/cpp/base/time_mojom_traits.h"

namespace mojo {

using browser_actuator_internals::mojom::MessageDirection;
using stream_transport::ClientSessionStartSnapshot;
using stream_transport::ClientSessionStartStatus;
using stream_transport::DownstreamDeliveryStatus;
using stream_transport::SessionEventSnapshot;
using stream_transport::SessionSnapshot;

// static
browser_actuator_internals::mojom::DownstreamDeliveryStatus
EnumTraits<browser_actuator_internals::mojom::DownstreamDeliveryStatus,
           DownstreamDeliveryStatus>::ToMojom(DownstreamDeliveryStatus input) {
  switch (input) {
    case DownstreamDeliveryStatus::kUnknown:
      return browser_actuator_internals::mojom::DownstreamDeliveryStatus::
          kUnknown;
    case DownstreamDeliveryStatus::kSuccess:
      return browser_actuator_internals::mojom::DownstreamDeliveryStatus::
          kSuccess;
    case DownstreamDeliveryStatus::kFailure:
      return browser_actuator_internals::mojom::DownstreamDeliveryStatus::
          kFailure;
  }
  NOTREACHED();
}

// static
std::optional<DownstreamDeliveryStatus>
EnumTraits<browser_actuator_internals::mojom::DownstreamDeliveryStatus,
           DownstreamDeliveryStatus>::
    FromMojom(
        browser_actuator_internals::mojom::DownstreamDeliveryStatus input) {
  switch (input) {
    case browser_actuator_internals::mojom::DownstreamDeliveryStatus::kUnknown:
      return DownstreamDeliveryStatus::kUnknown;
    case browser_actuator_internals::mojom::DownstreamDeliveryStatus::kSuccess:
      return DownstreamDeliveryStatus::kSuccess;
    case browser_actuator_internals::mojom::DownstreamDeliveryStatus::kFailure:
      return DownstreamDeliveryStatus::kFailure;
  }
  return std::nullopt;
}

// static
MessageDirection
StructTraits<browser_actuator_internals::mojom::RecordedEventDataView,
             SessionEventSnapshot>::direction(const SessionEventSnapshot& e) {
  return e.is_downstream ? MessageDirection::kDownstream
                         : MessageDirection::kUpstream;
}

// static
bool StructTraits<browser_actuator_internals::mojom::RecordedEventDataView,
                  SessionEventSnapshot>::
    Read(browser_actuator_internals::mojom::RecordedEventDataView data,
         SessionEventSnapshot* out) {
  MessageDirection direction;
  if (!data.ReadTimestamp(&out->timestamp) || !data.ReadDirection(&direction) ||
      !data.ReadPayloadTypes(&out->payload_types) ||
      !data.ReadMessage(&out->message) ||
      !data.ReadDownstreamStatus(&out->downstream_status)) {
    return false;
  }
  out->is_downstream = direction == MessageDirection::kDownstream;
  out->message_truncated = data.message_truncated();
  out->http_response_code = data.http_response_code();
  return true;
}

// static
uint32_t StructTraits<
    browser_actuator_internals::mojom::SessionSummaryDataView,
    SessionSnapshot>::total_downstream_messages(const SessionSnapshot& s) {
  return base::saturated_cast<uint32_t>(s.total_downstream_messages);
}

// static
uint32_t StructTraits<
    browser_actuator_internals::mojom::SessionSummaryDataView,
    SessionSnapshot>::total_upstream_messages(const SessionSnapshot& s) {
  return base::saturated_cast<uint32_t>(s.total_upstream_messages);
}

// static
uint32_t StructTraits<browser_actuator_internals::mojom::SessionSummaryDataView,
                      SessionSnapshot>::total_events(const SessionSnapshot& s) {
  return base::saturated_cast<uint32_t>(s.total_events);
}

// static
bool StructTraits<browser_actuator_internals::mojom::SessionSummaryDataView,
                  SessionSnapshot>::
    Read(browser_actuator_internals::mojom::SessionSummaryDataView data,
         SessionSnapshot* out) {
  if (!data.ReadSessionId(&out->session_id) ||
      !data.ReadStartWallTime(&out->start_wall_time) ||
      !data.ReadEndWallTime(&out->end_wall_time) ||
      !data.ReadEvents(&out->events)) {
    return false;
  }
  out->total_downstream_messages = data.total_downstream_messages();
  out->total_upstream_messages = data.total_upstream_messages();
  out->total_events = data.total_events();
  return true;
}

// static
browser_actuator_internals::mojom::ClientSessionStartStatus
EnumTraits<browser_actuator_internals::mojom::ClientSessionStartStatus,
           ClientSessionStartStatus>::ToMojom(ClientSessionStartStatus input) {
  switch (input) {
    case ClientSessionStartStatus::kPending:
      return browser_actuator_internals::mojom::ClientSessionStartStatus::
          kPending;
    case ClientSessionStartStatus::kGraduated:
      return browser_actuator_internals::mojom::ClientSessionStartStatus::
          kGraduated;
    case ClientSessionStartStatus::kAborted:
      return browser_actuator_internals::mojom::ClientSessionStartStatus::
          kAborted;
  }
  NOTREACHED();
}

// static
std::optional<ClientSessionStartStatus>
EnumTraits<browser_actuator_internals::mojom::ClientSessionStartStatus,
           ClientSessionStartStatus>::
    FromMojom(
        browser_actuator_internals::mojom::ClientSessionStartStatus input) {
  switch (input) {
    case browser_actuator_internals::mojom::ClientSessionStartStatus::kPending:
      return ClientSessionStartStatus::kPending;
    case browser_actuator_internals::mojom::ClientSessionStartStatus::
        kGraduated:
      return ClientSessionStartStatus::kGraduated;
    case browser_actuator_internals::mojom::ClientSessionStartStatus::kAborted:
      return ClientSessionStartStatus::kAborted;
  }
  return std::nullopt;
}

// static
bool StructTraits<
    browser_actuator_internals::mojom::ClientSessionStartSummaryDataView,
    ClientSessionStartSnapshot>::
    Read(browser_actuator_internals::mojom::ClientSessionStartSummaryDataView
             data,
         ClientSessionStartSnapshot* out) {
  if (!data.ReadSessionId(&out->session_id) || !data.ReadStatus(&out->status) ||
      !data.ReadCreatedWallTime(&out->created_wall_time) ||
      !data.ReadCompletedWallTime(&out->completed_wall_time) ||
      !data.ReadEvents(&out->events)) {
    return false;
  }
  out->http_response_code = data.http_response_code();
  return true;
}

}  // namespace mojo
