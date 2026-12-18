// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SESSION_IMPL_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SESSION_IMPL_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/stream_transport/internal/downstream_message_sequencer.h"
#include "components/stream_transport/internal/upstream_replay_buffer.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_session.h"

namespace browser_actuator {
class ActuatorDownstreamTypedPayload;
class ActuatorUpstreamMessage;
}  // namespace browser_actuator

namespace stream_transport {

class TransportChannel;
class TransportHandler;

// Implements TransportSession. Represents an active session instance between
// the server and Chrome instance.
class TransportSessionImpl : public TransportSession,
                             public TransportHandlerFactoryRegistry::Observer {
 public:
  // Number of consecutive downstream messages with invalid sequence numbers
  // before the channel tears down the session.
  static constexpr size_t kMaxConsecutiveInvalidSequenceNumbers = 3;

  // Number of consecutive downstream reorder-buffer overflows without
  // advancing the sequence cursor before the channel tears down the session.
  static constexpr size_t kMaxConsecutiveBufferFullErrors = 3;

  // Maximum number of resend/tombstone POSTs kept in flight concurrently per
  // session so resends do not starve normal upstream sends.
  static constexpr size_t kMaxInFlightResends = 8;

  // Maximum number of pending resend/tombstone sequence numbers queued per
  // session.
  static constexpr size_t kMaxQueuedResends =
      UpstreamReplayBuffer::kMaxSequencesPerLookup;

  // Maximum number of per-sequence resend attempt counters tracked per session.
  static constexpr size_t kMaxTrackedResendAttempts = 4096;

  // Errors returned from the ProcessPayload method below.
  enum class ProcessPayloadError {
    kChannelDisconnected,
    kNoFactoriesRegistered,
    kHandlerInstantiationFailed,
    kSessionNotFound,
  };

  // Runs right before a downstream message reaches any handler: once per
  // envelope on the stream path, and once per payload on the FCM wake-up path
  // (as a single-payload envelope with `sequence_number` 0). `session_id`
  // points into `message`. The callback must not keep either argument.
  using DownstreamMessageCallback = base::RepeatingCallback<void(
      std::string_view session_id,
      const browser_actuator::ActuatorDownstreamMessage& message)>;

  // Dispatches a prebuilt resend or tombstone envelope upstream and invokes
  // `callback` with the resulting HTTP status code (or -1 on local/network
  // failure).
  using ResendUpstreamCallback = base::RepeatingCallback<void(
      const browser_actuator::ActuatorUpstreamMessage& envelope,
      base::OnceCallback<void(int http_status_code)> callback)>;

  // Creates a `TransportSessionImpl` configured for `ingress_source`.
  // Sessions graduated from `InitIngressSource::kLocalChromeIngest` start with
  // `client_sequence_number_` seeded at 1 because sequence 1 was dispatched
  // during the client-initiated handshake.
  static std::unique_ptr<TransportSessionImpl> Create(
      std::string_view session_id,
      base::WeakPtr<TransportChannel> channel,
      InitIngressSource ingress_source,
      DownstreamMessageCallback on_downstream_message =
          DownstreamMessageCallback(),
      ResendUpstreamCallback resend_upstream_callback =
          ResendUpstreamCallback());

  TransportSessionImpl(std::string_view session_id,
                       base::WeakPtr<TransportChannel> channel,
                       DownstreamMessageCallback on_downstream_message =
                           DownstreamMessageCallback(),
                       ResendUpstreamCallback resend_upstream_callback =
                           ResendUpstreamCallback());
  ~TransportSessionImpl() override;

  TransportSessionImpl(const TransportSessionImpl&) = delete;
  TransportSessionImpl& operator=(const TransportSessionImpl&) = delete;

  // TransportSession implementation.
  std::string_view GetSessionId() const override;

  base::expected<void, SendUpstreamMessageError> SendUpstreamMessage(
      PayloadType payload_type,
      const google::protobuf::MessageLite& message) override;

  void OnWakeMessage(PayloadType payload_type,
                     std::string_view serialized_payload) override;

  void Close() override;

  // TransportHandlerFactoryRegistry::Observer implementation.
  void OnFactoryUnregistered(FactoryId factory_id) override;
  void OnRegistryDestroyed() override;

  base::TimeTicks start_time() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return start_time_;
  }

  base::TimeTicks last_activity_time() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return last_activity_time_;
  }

  int64_t client_sequence_number() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return client_sequence_number_;
  }

  // Routes the serialized bytes of a downstream payload of a given
  // `payload_type` to all active handlers registered to receive it. Handlers
  // are lazily instantiated from the registry on the first message receipt for
  // their payload_type, and each parses `serialized_payload` into its own
  // concrete message type. See TransportHandler for why parsing belongs to the
  // handler rather than to this layer.
  base::expected<void, ProcessPayloadError> ProcessPayload(
      PayloadType payload_type,
      std::string_view serialized_payload);

  // Processes a downstream message from the server by ordering it through the
  // session's sequencer and routing ready payloads to registered handlers.
  base::expected<void, DownstreamMessageSequencer::Error>
  ProcessDownstreamMessage(browser_actuator::ActuatorDownstreamMessage message);

  // Dispatches a sequence-0 `PayloadType::kControl` `ReconnectSession` wake
  // on an active session. Refreshes `last_activity_time_` and delivers the
  // synthesized command to control handlers with
  // `dispatching_sequence_number_` set to 0 while preserving `sequencer_`,
  // `last_seen_sequence_number_`, `stream_message_seen_`, and wake
  // deduplication bitmasks so repeated reconnect wakes succeed and
  // `WatchSessions` keeps its live resume cursor.
  void OnReconnectWake();

  // Last contiguous sequence number (>= 0) dispatched for the session, or -1
  // if no downstream message has been dispatched yet. Used for stream resume
  // positions (when > 0) and upstream reply correlation.
  int64_t last_seen_sequence_number() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return last_seen_sequence_number_;
  }
  bool has_last_seen_sequence_number() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return last_seen_sequence_number_ >= 0;
  }

  // Sequence number of the downstream message currently being dispatched on
  // the session's sequence (`0` on the out-of-band FCM wake-up path), or
  // `std::nullopt` outside an active `OnWakeMessage()`, `OnReconnectWake()`,
  // or `ProcessDownstreamMessage()` frame. Used by `ProbeTransportHandler` to
  // preserve `responding_to_sequence_number` across delayed probe replies.
  std::optional<int64_t> dispatching_sequence_number() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return dispatching_sequence_number_;
  }

  size_t consecutive_invalid_sequence_numbers() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return consecutive_invalid_sequence_numbers_;
  }

  size_t consecutive_buffer_full_errors() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return consecutive_buffer_full_errors_;
  }

  // Increments the sequence number for the next outgoing message.
  int64_t IncrementClientSequenceNumber() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return ++client_sequence_number_;
  }

  // Stores a sent upstream envelope in the session's replay buffer when
  // `kBrowserActuatorUpstreamReplay` is enabled.
  void BufferUpstreamMessage(
      const browser_actuator::ActuatorUpstreamMessage& envelope);

  // Queues and drains buffered resends / tombstones for
  // `[from_sequence_number, client_sequence_number_]` (capped per request).
  void HandleResendUpstream(int64_t from_sequence_number);

  // Advances the session's replay buffer acknowledgment watermark through
  // `sequence_number`, dropping acknowledged buffered envelopes and pruning
  // any queued resends at or below `sequence_number`. Only moves forward.
  void AckUpstreamThrough(int64_t sequence_number);

  UpstreamReplayBuffer& replay_buffer_for_testing() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return replay_buffer_;
  }

  size_t in_flight_resends_for_testing() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return in_flight_resends_.size();
  }
  size_t queued_resends_for_testing() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return resend_queue_.size();
  }

  base::WeakPtr<TransportSessionImpl> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  // Refreshes activity, notifies `on_downstream_message_` with a sequence-0
  // envelope, and dispatches `serialized_payload` to handlers with
  // `dispatching_sequence_number_` set to 0.
  // WARNING: may delete `this`, because an observer or handler may destroy the
  // session.
  void DispatchWakePayload(PayloadType payload_type,
                           std::string_view serialized_payload);

  // Processes a single downstream typed payload.
  // WARNING: may delete `this`, because a handler may destroy the session.
  void ProcessTypedPayload(
      const browser_actuator::ActuatorDownstreamTypedPayload& typed_payload);

  // Resolves and instantiates the handlers registered for a given
  // `payload_type`. If the factories for this payload type have not been
  // instantiated yet for this session, they are resolved from the registry,
  // instantiated, and added to the `routing_table_`.
  base::expected<void, ProcessPayloadError> ResolveHandlersForType(
      PayloadType payload_type);

  // Helper to resolve handlers for `payload_type` and safely dispatch to them
  // using a callback function.
  base::expected<void, ProcessPayloadError> DispatchToHandlers(
      PayloadType payload_type,
      base::FunctionRef<void(TransportHandler*)> dispatch_fn);

  struct ResendEnvelope;

  // Enqueues deduplicated resend sequence numbers from `window` in ascending
  // order up to `kMaxQueuedResends` and records request/truncation histograms.
  void EnqueueResendSequences(UpstreamReplayBuffer::SequenceWindow window)
      VALID_CONTEXT_REQUIRED(sequence_checker_);
  // Resolves `sequence_number` from `replay_buffer_` or builds a
  // `ControlCommand.upstream_unavailable` tombstone, setting `tombstone_reason`
  // only when returning a tombstone (`std::nullopt` for buffered envelopes).
  ResendEnvelope BuildResendEnvelope(int64_t sequence_number) const
      VALID_CONTEXT_REQUIRED(sequence_checker_);
  // Dispatches queued resend envelopes and tombstones up to
  // `kMaxInFlightResends` concurrently.
  // WARNING: may delete `this`, because dispatching a resend may synchronously
  // destroy the session via an observer or completion callback.
  void DrainResendQueue() VALID_CONTEXT_REQUIRED(sequence_checker_);
  // Records the resend HTTP status, frees the in-flight slot for
  // `sequence_number`, and drains any remaining queued resends.
  void OnResendComplete(int64_t sequence_number, int http_status_code);

  SEQUENCE_CHECKER(sequence_checker_);
  const std::string session_id_;
  base::WeakPtr<TransportChannel> channel_;
  const DownstreamMessageCallback on_downstream_message_;
  const ResendUpstreamCallback resend_upstream_callback_;

  const base::TimeTicks start_time_;
  base::TimeTicks last_activity_time_ GUARDED_BY_CONTEXT(sequence_checker_);
  DownstreamMessageSequencer sequencer_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Tracks the sequence number of the most recently dispatched downstream
  // message (>= 0), or -1 before any message is dispatched. Unlike
  // `sequencer_.last_seen_sequence_number()` (which advances to the end of a
  // drained batch at once), this advances message-by-message during a
  // multi-message drain so synchronous handlers observe the sequence number of
  // the message currently being handled when sending an upstream reply.
  int64_t last_seen_sequence_number_ GUARDED_BY_CONTEXT(sequence_checker_) = -1;
  // Set once `ProcessDownstreamMessage()` accepts any valid stream message
  // (including out-of-order messages buffered in `sequencer_`), permanently
  // ignoring late sequence-0 wake calls via `OnWakeMessage()`.
  bool stream_message_seen_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  // Bitmasks of `PayloadType` values already dispatched via `OnWakeMessage()`
  // at sequence 0. Non-empty wake payloads and empty wake-up pings (used on
  // `StartSession` to report live capabilities) are tracked separately so each
  // can fire at most once per payload type before the stream begins.
  uint32_t wake_payload_types_seen_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  uint32_t wake_empty_payload_types_seen_
      GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  size_t consecutive_invalid_sequence_numbers_
      GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  size_t consecutive_buffer_full_errors_ GUARDED_BY_CONTEXT(sequence_checker_) =
      0;
  int64_t client_sequence_number_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  UpstreamReplayBuffer replay_buffer_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Pending resend/tombstone sequence numbers ordered ascending. Envelopes are
  // resolved from `replay_buffer_` on dispatch in `DrainResendQueue()` so the
  // queue cannot amplify memory beyond `UpstreamReplayBuffer`'s caps or hold
  // expired entries past `max_age`.
  std::set<int64_t> resend_queue_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Sequence numbers with a resend/tombstone POST currently in flight.
  base::flat_set<int64_t> in_flight_resends_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // Per-sequence counter of resend attempts (incremented before each dispatch),
  // capped at `kMaxTrackedResendAttempts`.
  std::map<int64_t, int32_t> resend_attempts_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool draining_resends_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  std::optional<int64_t> dispatching_sequence_number_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Map that holds ownership of all active `TransportHandler` instances for
  // this session, keyed by their instantiating factory ID to guarantee a
  // maximum of one handler per FactoryId is created.
  base::flat_map<FactoryId, std::unique_ptr<TransportHandler>>
      factory_handler_map_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Routing table mapping each incoming `PayloadType` to the pointers of the
  // active handler instances that support it.
  base::flat_map<PayloadType, std::vector<raw_ptr<TransportHandler>>>
      routing_table_ GUARDED_BY_CONTEXT(sequence_checker_);

  base::ScopedObservation<TransportHandlerFactoryRegistry,
                          TransportHandlerFactoryRegistry::Observer>
      factory_registry_observation_ GUARDED_BY_CONTEXT(sequence_checker_){this};

  base::WeakPtrFactory<TransportSessionImpl> weak_ptr_factory_{this};
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SESSION_IMPL_H_
