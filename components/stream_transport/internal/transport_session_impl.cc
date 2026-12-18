// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/transport_session_impl.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/sharing_message/proto/actuator_downstream_message.pb.h"
#include "components/stream_transport/internal/downstream_message_sequencer.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/metrics_utils.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/upstream_replay_buffer.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/public/transport_channel.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_handler_factory.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_session_registry.h"

namespace stream_transport {
namespace {

// `Any::Is<T>()` is unavailable for LITE_RUNTIME protos, so `type_url` is
// compared by hand against `ExpectedTypeUrl(payload_type)`.
bool HasExpectedTypeUrl(
    const browser_actuator::ActuatorDownstreamTypedPayload& typed_payload,
    PayloadType payload_type) {
  return typed_payload.proto_payload().type_url() ==
         ExpectedTypeUrl(payload_type);
}

// Returns true if `message` carries a `ControlCommand` that tears down the
// session (`kCloseSession`) or channel (`kCloseChannel`). Although payload
// deserialization normally belongs to `TransportHandler` implementations,
// `TransportSessionImpl` intentionally peeks at `ControlCommand` prior to
// sequencing so that a missing earlier sequence number cannot stall teardown.
bool HasTerminatingControlCommand(
    const browser_actuator::ActuatorDownstreamMessage& message) {
  for (const auto& typed_payload : message.typed_payloads()) {
    if (FromDownstreamProtoPayloadType(typed_payload.payload_type()) !=
            PayloadType::kControl ||
        !HasExpectedTypeUrl(typed_payload, PayloadType::kControl)) {
      continue;
    }
    browser_actuator::ControlCommand command;
    if (!command.ParseFromString(typed_payload.proto_payload().value())) {
      continue;
    }
    if (command.command_case() ==
            browser_actuator::ControlCommand::kCloseSession ||
        command.command_case() ==
            browser_actuator::ControlCommand::kCloseChannel) {
      return true;
    }
  }
  return false;
}

}  // namespace

// static
std::unique_ptr<TransportSessionImpl> TransportSessionImpl::Create(
    std::string_view session_id,
    base::WeakPtr<TransportChannel> channel,
    InitIngressSource ingress_source,
    DownstreamMessageCallback on_downstream_message,
    ResendUpstreamCallback resend_upstream_callback) {
  auto session = std::make_unique<TransportSessionImpl>(
      session_id, std::move(channel), std::move(on_downstream_message),
      std::move(resend_upstream_callback));
  if (ingress_source == InitIngressSource::kLocalChromeIngest) {
    // Sequence 1 was already dispatched during the client-initiated handshake,
    // so seed the sequence cursor at 1 and start subsequent sends at 2.
    session->IncrementClientSequenceNumber();
  }
  return session;
}

TransportSessionImpl::TransportSessionImpl(
    std::string_view session_id,
    base::WeakPtr<TransportChannel> channel,
    DownstreamMessageCallback on_downstream_message,
    ResendUpstreamCallback resend_upstream_callback)
    : session_id_(session_id),
      channel_(std::move(channel)),
      on_downstream_message_(std::move(on_downstream_message)),
      resend_upstream_callback_(std::move(resend_upstream_callback)),
      start_time_(base::TimeTicks::Now()),
      last_activity_time_(start_time_) {
  DCHECK(channel_);
}

TransportSessionImpl::~TransportSessionImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

std::string_view TransportSessionImpl::GetSessionId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return session_id_;
}

void TransportSessionImpl::BufferUpstreamMessage(
    const browser_actuator::ActuatorUpstreamMessage& envelope) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(kBrowserActuatorUpstreamReplay)) {
    return;
  }
  replay_buffer_.Add(envelope);
}

struct TransportSessionImpl::ResendEnvelope {
  browser_actuator::ActuatorUpstreamMessage envelope;
  std::optional<UpstreamReplayTombstoneReason> tombstone_reason;
};

void TransportSessionImpl::AckUpstreamThrough(int64_t sequence_number) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (sequence_number > client_sequence_number_) {
    DLOG(WARNING) << "Clamping upstream ack sequence number " << sequence_number
                  << " to current client sequence number "
                  << client_sequence_number_;
    sequence_number = client_sequence_number_;
  }
  if (sequence_number <= 0) {
    return;
  }
  resend_attempts_.erase(resend_attempts_.begin(),
                         resend_attempts_.upper_bound(sequence_number));
  resend_queue_.erase(resend_queue_.begin(),
                      resend_queue_.upper_bound(sequence_number));
  if (base::FeatureList::IsEnabled(kBrowserActuatorUpstreamReplay)) {
    replay_buffer_.AckThrough(sequence_number);
  }
}

void TransportSessionImpl::HandleResendUpstream(int64_t from_sequence_number) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_activity_time_ = base::TimeTicks::Now();

  std::optional<UpstreamReplayBuffer::SequenceWindow> window =
      UpstreamReplayBuffer::RequestedWindow(from_sequence_number,
                                            client_sequence_number_);
  if (!window.has_value() || window->Size() == 0) {
    return;
  }

  EnqueueResendSequences(*window);
  DrainResendQueue();
}

void TransportSessionImpl::EnqueueResendSequences(
    UpstreamReplayBuffer::SequenceWindow window) {
  const bool replay_enabled =
      base::FeatureList::IsEnabled(kBrowserActuatorUpstreamReplay);
  if (replay_enabled) {
    replay_buffer_.PruneExpired();
  }

  bool queue_truncated = window.truncated;
  size_t resends_enqueued = 0;
  size_t tombstones_enqueued = 0;
  const size_t count = window.Size();
  // `window.first + (count - 1) == window.last <= INT64_MAX`, so `seq` cannot
  // overflow `int64_t` and sequences are visited in ascending order so earlier
  // holes take priority if `kMaxQueuedResends` is reached.
  for (size_t i = 0; i < count; ++i) {
    const int64_t seq =
        base::CheckAdd(window.first, base::checked_cast<int64_t>(i))
            .ValueOrDie();
    if (in_flight_resends_.contains(seq) || resend_queue_.contains(seq)) {
      continue;
    }
    if (resend_queue_.size() >= kMaxQueuedResends) {
      queue_truncated = true;
      break;
    }
    resend_queue_.insert(seq);
    if (replay_enabled && replay_buffer_.Contains(seq)) {
      ++resends_enqueued;
    } else {
      ++tombstones_enqueued;
    }
  }

  RecordUpstreamReplayResendQueueTruncated(queue_truncated);
  if (resends_enqueued > 0 || tombstones_enqueued > 0) {
    RecordUpstreamReplayRequestCounts(resends_enqueued, tombstones_enqueued);
  }
}

namespace {

UpstreamReplayTombstoneReason ToMetricTombstoneReason(
    browser_actuator::ControlCommand::UpstreamUnavailable::Reason reason) {
  using Unavailable = browser_actuator::ControlCommand::UpstreamUnavailable;
  switch (reason) {
    case Unavailable::REASON_EVICTED:
      return UpstreamReplayTombstoneReason::kEvicted;
    case Unavailable::REASON_OVERSIZED:
      return UpstreamReplayTombstoneReason::kOversized;
    case Unavailable::REASON_NOT_BUFFERED:
      return UpstreamReplayTombstoneReason::kNotBuffered;
    case Unavailable::REASON_REPLAY_DISABLED:
      return UpstreamReplayTombstoneReason::kReplayDisabled;
    case Unavailable::REASON_UNSPECIFIED:
    default:
      return UpstreamReplayTombstoneReason::kUnspecified;
  }
}

}  // namespace

TransportSessionImpl::ResendEnvelope TransportSessionImpl::BuildResendEnvelope(
    int64_t sequence_number) const {
  using Unavailable = browser_actuator::ControlCommand::UpstreamUnavailable;
  Unavailable::Reason reason = Unavailable::REASON_REPLAY_DISABLED;
  if (base::FeatureList::IsEnabled(kBrowserActuatorUpstreamReplay)) {
    if (const browser_actuator::ActuatorUpstreamMessage* found =
            replay_buffer_.Find(sequence_number)) {
      return ResendEnvelope{.envelope = *found,
                            .tombstone_reason = std::nullopt};
    }
    reason = replay_buffer_.ClassifyMissing(sequence_number);
  }

  browser_actuator::ControlCommand control_command;
  control_command.mutable_upstream_unavailable()->set_reason(reason);

  browser_actuator::ActuatorUpstreamMessage tombstone;
  tombstone.set_session_id(session_id_);
  tombstone.set_client_sequence_number(sequence_number);
  browser_actuator::ActuatorUpstreamTypedPayload* typed_payload =
      tombstone.add_typed_payloads();
  typed_payload->set_payload_type(
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  google::protobuf::Any* any_proto = typed_payload->mutable_proto_payload();
  any_proto->set_type_url(std::string(ExpectedTypeUrl(PayloadType::kControl)));
  any_proto->set_value(control_command.SerializeAsString());
  return ResendEnvelope{.envelope = std::move(tombstone),
                        .tombstone_reason = ToMetricTombstoneReason(reason)};
}

void TransportSessionImpl::DrainResendQueue() {
  if (draining_resends_ || !resend_upstream_callback_) {
    return;
  }
  if (!resend_queue_.empty() &&
      in_flight_resends_.size() < kMaxInFlightResends &&
      base::FeatureList::IsEnabled(kBrowserActuatorUpstreamReplay)) {
    replay_buffer_.PruneExpired();
  }
  base::WeakPtr<TransportSessionImpl> weak_this = GetWeakPtr();
  draining_resends_ = true;
  while (in_flight_resends_.size() < kMaxInFlightResends &&
         !resend_queue_.empty()) {
    auto it = resend_queue_.begin();
    const int64_t seq = *it;
    resend_queue_.erase(it);

    ResendEnvelope resend = BuildResendEnvelope(seq);

    auto attempt_it = resend_attempts_.find(seq);
    if (attempt_it == resend_attempts_.end()) {
      if (resend_attempts_.size() >= kMaxTrackedResendAttempts) {
        // Evicting the lowest sequence's counter causes any later resend of
        // that sequence to restart at `resend_attempt = 1`, which is harmless
        // on the server because the envelope payload is unchanged.
        resend_attempts_.erase(resend_attempts_.begin());
      }
      attempt_it = resend_attempts_.emplace(seq, 0).first;
    }
    if (attempt_it->second < std::numeric_limits<int32_t>::max()) {
      ++attempt_it->second;
    }
    resend.envelope.set_resend_attempt(attempt_it->second);

    if (resend.tombstone_reason.has_value()) {
      RecordUpstreamReplayItemDispatched(UpstreamReplayItemType::kTombstone);
      RecordUpstreamReplayTombstoneReason(*resend.tombstone_reason);
    } else {
      RecordUpstreamReplayItemDispatched(UpstreamReplayItemType::kResend);
    }

    in_flight_resends_.insert(seq);
    resend_upstream_callback_.Run(
        resend.envelope, base::BindOnce(&TransportSessionImpl::OnResendComplete,
                                        weak_this, seq));
    if (!weak_this) {
      return;
    }
  }
  draining_resends_ = false;
}

void TransportSessionImpl::OnResendComplete(int64_t sequence_number,
                                            int http_status_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  in_flight_resends_.erase(sequence_number);
  RecordUpstreamReplayResendHttpStatus(http_status_code);
  DrainResendQueue();
}

base::expected<void, SendUpstreamMessageError>
TransportSessionImpl::SendUpstreamMessage(
    PayloadType payload_type,
    const google::protobuf::MessageLite& message) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_activity_time_ = base::TimeTicks::Now();
  if (channel_) {
    std::optional<int64_t> responding_to_sequence_number =
        (payload_type == PayloadType::kControl ||
         payload_type == PayloadType::kProbe)
            ? dispatching_sequence_number_
            : std::nullopt;
    channel_->SendUpstreamMessage(session_id_, payload_type, message,
                                  responding_to_sequence_number);
    return {};
  }
  return base::unexpected(SendUpstreamMessageError::kChannelDisconnected);
}

void TransportSessionImpl::OnWakeMessage(PayloadType payload_type,
                                         std::string_view serialized_payload) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This entry point exists for the out-of-band FCM wake-up path, which
  // carries `sequence_number = 0`. Ignore late or duplicate wake payloads once
  // the session has already processed the payload type at sequence 0 or
  // accepted any message on the downstream stream.
  CHECK(static_cast<uint32_t>(payload_type) < 32u);
  const uint32_t payload_bit = 1u << static_cast<uint32_t>(payload_type);
  uint32_t& seen_mask = serialized_payload.empty()
                            ? wake_empty_payload_types_seen_
                            : wake_payload_types_seen_;
  if (stream_message_seen_ || (seen_mask & payload_bit) != 0) {
    return;
  }
  // Internal invariant: `sequencer_` only advances past 0 via
  // `ProcessDownstreamMessage()`, which sets `stream_message_seen_` on every
  // accepted message, so untrusted network input cannot violate this.
  CHECK_LE(sequencer_.last_seen_sequence_number(), 0);
  seen_mask |= payload_bit;
  sequencer_.AdvanceLastSeenTo(0);
  last_seen_sequence_number_ = std::max<int64_t>(last_seen_sequence_number_, 0);
  DispatchWakePayload(payload_type, serialized_payload);
}

void TransportSessionImpl::OnReconnectWake() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  browser_actuator::ControlCommand command;
  command.mutable_reconnect_session();
  DispatchWakePayload(PayloadType::kControl, command.SerializeAsString());
}

void TransportSessionImpl::DispatchWakePayload(
    PayloadType payload_type,
    std::string_view serialized_payload) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_activity_time_ = base::TimeTicks::Now();
  base::WeakPtr<TransportSessionImpl> weak_this = GetWeakPtr();
  if (on_downstream_message_) {
    // Report each wake payload to observers as a single-payload sequence-0
    // envelope before dispatching to handlers.
    browser_actuator::ActuatorDownstreamMessage envelope;
    envelope.set_session_id(session_id_);
    envelope.set_sequence_number(0);
    browser_actuator::ActuatorDownstreamTypedPayload* typed_payload =
        envelope.add_typed_payloads();
    if (payload_type == PayloadType::kUnspecified) {
      typed_payload->set_payload_type(
          browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_UNSPECIFIED);
    } else {
      typed_payload->set_payload_type(
          ToDownstreamProtoPayloadType(payload_type));
      typed_payload->mutable_proto_payload()->set_type_url(
          std::string(ExpectedTypeUrl(payload_type)));
    }
    typed_payload->mutable_proto_payload()->set_value(
        std::string(serialized_payload));
    on_downstream_message_.Run(envelope.session_id(), envelope);
    if (!weak_this) {
      return;
    }
  }
  const std::optional<int64_t> previous_dispatching_sequence =
      dispatching_sequence_number_;
  dispatching_sequence_number_ = 0;
  base::expected<void, ProcessPayloadError> result =
      ProcessPayload(payload_type, serialized_payload);
  if (weak_this) {
    dispatching_sequence_number_ = previous_dispatching_sequence;
  }
  if (!result.has_value()) {
    DLOG(WARNING) << "Failed to process payload error: "
                  << static_cast<int>(result.error());
  }
}

void TransportSessionImpl::Close() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!channel_) {
    return;
  }
  const std::string session_id = session_id_;
  browser_actuator::ControlCommand command;
  command.mutable_close_session();
  channel_->SendUpstreamMessage(session_id, PayloadType::kControl, command,
                                /*responding_to_sequence_number=*/std::nullopt);
  if (!channel_) {
    return;
  }
  if (TransportSessionRegistry* registry = channel_->GetSessionRegistry()) {
    registry->DestroySession(session_id);
  }
}

base::expected<void, TransportSessionImpl::ProcessPayloadError>
TransportSessionImpl::ProcessPayload(PayloadType payload_type,
                                     std::string_view serialized_payload) {
  return DispatchToHandlers(payload_type, [payload_type, serialized_payload](
                                              TransportHandler* handler) {
    handler->OnMessage(payload_type, serialized_payload);
  });
}

base::expected<void, TransportSessionImpl::ProcessPayloadError>
TransportSessionImpl::DispatchToHandlers(
    PayloadType payload_type,
    base::FunctionRef<void(TransportHandler*)> dispatch_fn) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!channel_) {
    return base::unexpected(ProcessPayloadError::kChannelDisconnected);
  }

  auto result = ResolveHandlersForType(payload_type);
  if (!result.has_value()) {
    return result;
  }

  base::WeakPtr<TransportSessionImpl> session = GetWeakPtr();
  auto it = routing_table_.find(payload_type);
  if (it != routing_table_.end()) {
    std::vector<TransportHandler*> handlers;
    handlers.reserve(it->second.size());
    for (const raw_ptr<TransportHandler>& handler : it->second) {
      handlers.push_back(handler.get());
    }
    for (TransportHandler* handler : handlers) {
      if (!session) {
        break;
      }
      auto current_it = routing_table_.find(payload_type);
      if (current_it == routing_table_.end() ||
          !std::ranges::contains(current_it->second, handler)) {
        continue;
      }
      dispatch_fn(handler);
    }
  }

  // WARNING: `this` may have been deleted if `session` is null. Do not access
  // any member variables here.
  return {};
}

base::expected<void, TransportSessionImpl::ProcessPayloadError>
TransportSessionImpl::ResolveHandlersForType(PayloadType payload_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!channel_) {
    return base::unexpected(ProcessPayloadError::kChannelDisconnected);
  }

  TransportHandlerFactoryRegistry* registry =
      channel_->GetHandlerFactoryRegistry();
  CHECK(registry);
  if (!factory_registry_observation_.IsObserving()) {
    factory_registry_observation_.Observe(registry);
  }

  std::vector<TransportHandlerFactory*> factories =
      registry->GetFactories(payload_type);
  if (factories.empty()) {
    return base::unexpected(ProcessPayloadError::kNoFactoriesRegistered);
  }

  bool has_active_handler = false;
  base::WeakPtr<TransportSessionImpl> session = GetWeakPtr();
  for (TransportHandlerFactory* factory : factories) {
    FactoryId factory_id = factory->GetFactoryId();
    if (factory_handler_map_.contains(factory_id)) {
      has_active_handler = true;
      continue;  // Previously instantiated
    }

    std::unique_ptr<TransportHandler> handler = factory->OnNewSession(this);
    if (!session) {
      return base::unexpected(ProcessPayloadError::kSessionNotFound);
    }
    if (!handler) {
      continue;
    }
    has_active_handler = true;
    for (PayloadType supported_type : factory->GetSupportedPayloadTypes()) {
      routing_table_[supported_type].push_back(handler.get());
    }
    factory_handler_map_[factory_id] = std::move(handler);
  }

  if (!has_active_handler) {
    return base::unexpected(ProcessPayloadError::kHandlerInstantiationFailed);
  }

  return {};
}

void TransportSessionImpl::OnFactoryUnregistered(FactoryId factory_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto handler_it = factory_handler_map_.find(factory_id);
  if (handler_it == factory_handler_map_.end()) {
    return;
  }

  std::unique_ptr<TransportHandler> handler = std::move(handler_it->second);
  factory_handler_map_.erase(handler_it);

  for (auto routing_it = routing_table_.begin();
       routing_it != routing_table_.end();) {
    std::erase(routing_it->second, handler.get());
    if (routing_it->second.empty()) {
      routing_it = routing_table_.erase(routing_it);
    } else {
      ++routing_it;
    }
  }
}

void TransportSessionImpl::OnRegistryDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  factory_registry_observation_.Reset();
}

base::expected<void, DownstreamMessageSequencer::Error>
TransportSessionImpl::ProcessDownstreamMessage(
    browser_actuator::ActuatorDownstreamMessage message) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(crbug.com/563605505): Consider whether server heartbeat messages
  // should count as session activity.
  last_activity_time_ = base::TimeTicks::Now();
  const bool is_new_terminating_command =
      DownstreamMessageSequencer::IsValidSequenceNumber(
          message.sequence_number()) &&
      message.sequence_number() > sequencer_.last_seen_sequence_number() &&
      HasTerminatingControlCommand(message);

  std::vector<browser_actuator::ActuatorDownstreamMessage> deliverable;
  if (is_new_terminating_command) {
    consecutive_invalid_sequence_numbers_ = 0;
    consecutive_buffer_full_errors_ = 0;
    // Flush any buffered messages and bypass capacity-bounded buffering so a
    // full reorder buffer cannot reject session or channel teardown.
    deliverable = sequencer_.Flush();
    auto it = std::upper_bound(
        deliverable.begin(), deliverable.end(), message.sequence_number(),
        [](int64_t seq,
           const browser_actuator::ActuatorDownstreamMessage& msg) {
          return seq < msg.sequence_number();
        });
    deliverable.insert(it, std::move(message));
    sequencer_.AdvanceLastSeenTo(deliverable.back().sequence_number());
    stream_message_seen_ = true;
  } else {
    base::expected<std::vector<browser_actuator::ActuatorDownstreamMessage>,
                   DownstreamMessageSequencer::Error>
        ready_messages = sequencer_.AddMessage(std::move(message));
    if (!ready_messages.has_value()) {
      switch (ready_messages.error()) {
        case DownstreamMessageSequencer::Error::kInvalidSequenceNumber:
          ++consecutive_invalid_sequence_numbers_;
          break;
        case DownstreamMessageSequencer::Error::kBufferFull:
          ++consecutive_buffer_full_errors_;
          break;
      }
      return base::unexpected(ready_messages.error());
    }
    stream_message_seen_ = true;
    consecutive_invalid_sequence_numbers_ = 0;
    deliverable = std::move(*ready_messages);
    if (!deliverable.empty()) {
      consecutive_buffer_full_errors_ = 0;
    }
  }

  base::WeakPtr<TransportSessionImpl> weak_this = GetWeakPtr();
  for (const auto& ready_message : deliverable) {
    if (!weak_this) {
      break;
    }
    if (on_downstream_message_) {
      on_downstream_message_.Run(ready_message.session_id(), ready_message);
      if (!weak_this) {
        break;
      }
    }
    last_seen_sequence_number_ = ready_message.sequence_number();
    dispatching_sequence_number_ = ready_message.sequence_number();
    for (const auto& typed_payload : ready_message.typed_payloads()) {
      // A handler's OnMessage() may have synchronously destroyed this session.
      if (!weak_this) {
        break;
      }
      ProcessTypedPayload(typed_payload);
    }
  }
  if (weak_this) {
    dispatching_sequence_number_.reset();
  }
  return {};
}

void TransportSessionImpl::ProcessTypedPayload(
    const browser_actuator::ActuatorDownstreamTypedPayload& typed_payload) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::optional<PayloadType> payload_type =
      FromDownstreamProtoPayloadType(typed_payload.payload_type());
  if (!payload_type.has_value()) {
    DLOG(WARNING) << "Ignoring payload with unspecified or unknown type: "
                  << typed_payload.payload_type();
    RecordDownstreamPayloadDropped(DownstreamPayloadDropReason::kUnknownType);
    return;
  }

  if (!HasExpectedTypeUrl(typed_payload, *payload_type)) {
    DLOG(WARNING) << "Ignoring payload with unexpected type_url: "
                  << typed_payload.proto_payload().type_url()
                  << ", expected: " << ExpectedTypeUrl(*payload_type);
    RecordDownstreamPayloadDropped(
        DownstreamPayloadDropReason::kTypeUrlMismatch);
    return;
  }

  auto result =
      ProcessPayload(*payload_type, typed_payload.proto_payload().value());
  // WARNING: `this` may have been deleted by a handler. Do not access any
  // member variables here.
  if (!result.has_value()) {
    DLOG(WARNING) << "Failed to process payload "
                  << "error: " << static_cast<int>(result.error());
    RecordDownstreamPayloadDropped(
        result.error() == ProcessPayloadError::kNoFactoriesRegistered
            ? DownstreamPayloadDropReason::kNoHandler
            : DownstreamPayloadDropReason::kDispatchFailed);
  }
}

}  // namespace stream_transport
