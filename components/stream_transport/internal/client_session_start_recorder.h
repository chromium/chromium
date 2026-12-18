// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_CLIENT_SESSION_START_RECORDER_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_CLIENT_SESSION_START_RECORDER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/transport_message_observer.h"
#include "components/stream_transport/public/transport_session_registry.h"

namespace browser_actuator {
class ActuatorDownstreamMessage;
class ActuatorUpstreamMessage;
}  // namespace browser_actuator

namespace stream_transport {

class TransportHandlerFactoryRegistry;
class TransportSession;

// Lifecycle state of a recorded client-initiated session start attempt (`seq=1`
// dispatched before stream registration).
enum class ClientSessionStartStatus {
  // Initial `seq=1` upstream message is in flight awaiting server response.
  kPending,
  // Server acknowledged `seq=1` and the session registered on the stream.
  kGraduated,
  // Start failed, was cancelled, or hit a local limit before registration.
  kAborted,
};

// Diagnostic snapshot of one client-initiated session start attempt, converted
// for consumers (such as chrome://browser-actuator-internals) so callers do not
// need a dependency on the transport protos.
struct ClientSessionStartSnapshot {
  ClientSessionStartSnapshot();
  ClientSessionStartSnapshot(const ClientSessionStartSnapshot&);
  ClientSessionStartSnapshot(ClientSessionStartSnapshot&&) noexcept;
  ClientSessionStartSnapshot& operator=(const ClientSessionStartSnapshot&);
  ClientSessionStartSnapshot& operator=(ClientSessionStartSnapshot&&) noexcept;
  ~ClientSessionStartSnapshot();

  std::string session_id;
  ClientSessionStartStatus status = ClientSessionStartStatus::kPending;
  // HTTP status code (or negative error code) for the initial `seq=1` request,
  // or 0 while still in flight.
  int http_response_code = 0;
  base::Time created_wall_time;
  // Null while `status == ClientSessionStartStatus::kPending`.
  std::optional<base::Time> completed_wall_time;
  // Recorded pre-graduation upstream events (initial `seq=1` message and any
  // unregistered cleanup message such as `CloseSession`), oldest first.
  std::vector<SessionEventSnapshot> events;
};

// Dedicated diagnostic recorder for client-initiated session start attempts
// (`client_sequence_number == 1` sent before `OnSessionRegistered()`).
//
// Kept separate from `SessionStreamRecorderFactory` so stream-registered
// session recording remains single-purpose while pre-graduation client starts
// (pending, graduated, and aborted) stay inspectable in a bounded FIFO history.
class ClientSessionStartRecorder : public TransportSessionRegistry::Observer,
                                   public TransportMessageObserver {
 public:
  // Maximum number of client-initiated start attempts retained in memory.
  static constexpr size_t kMaxRecordedStarts = 32;

  explicit ClientSessionStartRecorder(
      const TransportHandlerFactoryRegistry* handler_registry = nullptr);
  ~ClientSessionStartRecorder() override;

  ClientSessionStartRecorder(const ClientSessionStartRecorder&) = delete;
  ClientSessionStartRecorder& operator=(const ClientSessionStartRecorder&) =
      delete;

  // Updates the optional registry queried to decode feature-specific
  // `proto_payload` bytes at message-record time. Must be cleared to `nullptr`
  // before the pointed-to registry is destroyed.
  void SetHandlerFactoryRegistry(
      const TransportHandlerFactoryRegistry* handler_registry);

  // TransportSessionRegistry::Observer:
  void OnSessionRegistered(TransportSession* session) override;
  void OnSessionRemoved(std::string_view session_id) override;

  // TransportMessageObserver:
  void OnDownstreamMessage(
      std::string_view session_id,
      const browser_actuator::ActuatorDownstreamMessage& message,
      DownstreamDeliveryStatus status) override;
  void OnUpstreamMessage(
      std::string_view session_id,
      const browser_actuator::ActuatorUpstreamMessage& message,
      int http_response_code) override;
  void OnClientSessionStartGraduated(std::string_view session_id) override;
  void OnClientSessionStartAborted(std::string_view session_id) override;

  // Returns all recorded client-initiated start attempts, newest first.
  // `max_message_bytes` caps the JSON size of each recorded event's `message`.
  std::vector<ClientSessionStartSnapshot> GetAllStarts(
      size_t max_message_bytes) const;

  // Clears all recorded start attempts and tracked registered session IDs
  // (e.g. on sign-out, primary account switch, or service shutdown).
  void Clear();

 private:
  struct StartRecord {
    explicit StartRecord(std::string_view session_id);
    StartRecord(StartRecord&&) noexcept;
    StartRecord& operator=(StartRecord&&) noexcept;
    ~StartRecord();

    std::string session_id;
    ClientSessionStartStatus status = ClientSessionStartStatus::kPending;
    int http_response_code = 0;
    // Reuses `SessionStreamRecorder` for timestamps, probe-payload scrubbing,
    // inner `proto_payload` decoding/validation, response code updates, and
    // snapshot serialization.
    std::unique_ptr<SessionStreamRecorder> recorder;
  };

  void HandleUpstreamResponse(std::string_view session_id,
                              int64_t seq,
                              int http_response_code);
  void CompleteRecord(StartRecord& record, ClientSessionStartStatus status);
  StartRecord* FindNewestPendingRecord(std::string_view session_id);

  SEQUENCE_CHECKER(sequence_checker_);

  // Bounded FIFO history of client-initiated start attempts, oldest first.
  base::circular_deque<StartRecord> records_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Session IDs currently registered on the stream, used to ignore the first
  // upstream `seq=1` message of stream-initiated sessions.
  base::flat_set<std::string> registered_sessions_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Optional registry used to decode feature-specific `proto_payload` bytes
  // when messages are recorded. Must be cleared via
  // `SetHandlerFactoryRegistry(nullptr)` before the registry is destroyed.
  raw_ptr<const TransportHandlerFactoryRegistry> handler_registry_
      GUARDED_BY_CONTEXT(sequence_checker_) = nullptr;
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_CLIENT_SESSION_START_RECORDER_H_
