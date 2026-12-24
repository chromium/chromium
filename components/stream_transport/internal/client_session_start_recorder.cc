// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/client_session_start_recorder.h"

#include <stdint.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/adapters.h"
#include "base/sequence_checker.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/public/transport_session.h"

namespace stream_transport {

ClientSessionStartSnapshot::ClientSessionStartSnapshot() = default;
ClientSessionStartSnapshot::ClientSessionStartSnapshot(
    const ClientSessionStartSnapshot&) = default;
ClientSessionStartSnapshot::ClientSessionStartSnapshot(
    ClientSessionStartSnapshot&&) noexcept = default;
ClientSessionStartSnapshot& ClientSessionStartSnapshot::operator=(
    const ClientSessionStartSnapshot&) = default;
ClientSessionStartSnapshot& ClientSessionStartSnapshot::operator=(
    ClientSessionStartSnapshot&&) noexcept = default;
ClientSessionStartSnapshot::~ClientSessionStartSnapshot() = default;

ClientSessionStartRecorder::StartRecord::StartRecord(
    std::string_view session_id)
    : session_id(session_id),
      recorder(std::make_unique<SessionStreamRecorder>(session_id)) {}

ClientSessionStartRecorder::StartRecord::StartRecord(StartRecord&&) noexcept =
    default;
ClientSessionStartRecorder::StartRecord&
ClientSessionStartRecorder::StartRecord::operator=(StartRecord&&) noexcept =
    default;
ClientSessionStartRecorder::StartRecord::~StartRecord() = default;

ClientSessionStartRecorder::ClientSessionStartRecorder(
    const TransportHandlerFactoryRegistry* handler_registry)
    : handler_registry_(handler_registry) {}

ClientSessionStartRecorder::~ClientSessionStartRecorder() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ClientSessionStartRecorder::SetHandlerFactoryRegistry(
    const TransportHandlerFactoryRegistry* handler_registry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  handler_registry_ = handler_registry;
}

void ClientSessionStartRecorder::OnSessionRegistered(
    TransportSession* session) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!session) {
    return;
  }
  // Track registration solely to ignore messages belonging to registered
  // sessions. Graduation is reported explicitly via
  // `OnClientSessionStartGraduated()` so a concurrent `WakeSession()` or
  // `CreateSession()` cannot promote an in-flight `seq=1` start.
  registered_sessions_.insert(std::string(session->GetSessionId()));
}

void ClientSessionStartRecorder::OnSessionRemoved(std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  registered_sessions_.erase(session_id);
}

void ClientSessionStartRecorder::OnDownstreamMessage(
    std::string_view session_id,
    const browser_actuator::ActuatorDownstreamMessage& message,
    DownstreamDeliveryStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Downstream messages only apply to stream-registered sessions, recorded by
  // `SessionStreamRecorderFactory`.
}

void ClientSessionStartRecorder::OnUpstreamMessage(
    std::string_view session_id,
    const browser_actuator::ActuatorUpstreamMessage& message,
    int http_response_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (registered_sessions_.contains(session_id)) {
    // Ignore stream-registered sessions' messages and responses (tracked by
    // `SessionStreamRecorderFactory`). `TransportChannelImpl` delivers the
    // initial `seq=1` response before invoking `ClientSessionStarter`'s
    // completion callback, so client-initiated starts receive their response
    // code prior to registration.
    return;
  }

  const int64_t seq = message.client_sequence_number();
  if (http_response_code != 0) {
    HandleUpstreamResponse(session_id, seq, http_response_code);
    return;
  }

  if (seq == 1) {
    // Any earlier still-pending attempt for the same `session_id` has been
    // superseded.
    if (StartRecord* existing_pending = FindNewestPendingRecord(session_id)) {
      CompleteRecord(*existing_pending, ClientSessionStartStatus::kAborted);
    }
    if (records_.size() >= kMaxRecordedStarts) {
      records_.pop_front();
    }
    records_.emplace_back(session_id);
    records_.back().recorder->RecordUpstreamMessage(
        message, /*http_response_code=*/0, handler_registry_.get());
    return;
  }

  // Record unregistered follow-up messages (e.g. `seq=2` `CloseSession`
  // cleanup sent after a post-2xx cancellation or session-limit rejection) on
  // the matching pending start record.
  if (StartRecord* pending = FindNewestPendingRecord(session_id)) {
    pending->recorder->RecordUpstreamMessage(message, /*http_response_code=*/0,
                                             handler_registry_.get());
  }
}

void ClientSessionStartRecorder::OnClientSessionStartGraduated(
    std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (StartRecord* pending = FindNewestPendingRecord(session_id)) {
    CompleteRecord(*pending, ClientSessionStartStatus::kGraduated);
  }
}

void ClientSessionStartRecorder::OnClientSessionStartAborted(
    std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (StartRecord* pending = FindNewestPendingRecord(session_id)) {
    CompleteRecord(*pending, ClientSessionStartStatus::kAborted);
  }
}

std::vector<ClientSessionStartSnapshot>
ClientSessionStartRecorder::GetAllStarts(size_t max_message_bytes) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<ClientSessionStartSnapshot> snapshots;
  snapshots.reserve(records_.size());

  for (const StartRecord& record : base::Reversed(records_)) {
    SessionSnapshot session_snapshot = record.recorder->BuildSnapshot(
        record.recorder->entries().size(), max_message_bytes);
    ClientSessionStartSnapshot snapshot;
    snapshot.session_id = record.session_id;
    snapshot.status = record.status;
    snapshot.http_response_code = record.http_response_code;
    snapshot.created_wall_time = session_snapshot.start_wall_time;
    snapshot.completed_wall_time = session_snapshot.end_wall_time;
    snapshot.events = std::move(session_snapshot.events);
    snapshots.push_back(std::move(snapshot));
  }

  return snapshots;
}

void ClientSessionStartRecorder::Clear() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  records_.clear();
  registered_sessions_.clear();
}

void ClientSessionStartRecorder::HandleUpstreamResponse(
    std::string_view session_id,
    int64_t seq,
    int http_response_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Update the newest pending or aborted record for `session_id` (aborted
  // records may still receive the async completion for a cleanup
  // `CloseSession` message sent just before `OnClientSessionStartAborted`).
  // Stop as soon as a `kGraduated` record is reached so a retried session's
  // post-close `seq=2` completion cannot overwrite an earlier aborted attempt.
  for (StartRecord& record : base::Reversed(records_)) {
    if (record.session_id != session_id) {
      continue;
    }
    if (record.status == ClientSessionStartStatus::kGraduated) {
      return;
    }
    if (record.recorder->UpdateUpstreamResponseCode(seq, http_response_code)) {
      if (seq == 1) {
        record.http_response_code = http_response_code;
      }
      return;
    }
  }
}

void ClientSessionStartRecorder::CompleteRecord(
    StartRecord& record, ClientSessionStartStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  record.status = status;
  record.recorder->MarkSessionClosed();
}

ClientSessionStartRecorder::StartRecord*
ClientSessionStartRecorder::FindNewestPendingRecord(
    std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (StartRecord& record : base::Reversed(records_)) {
    if (record.session_id == session_id &&
        record.status == ClientSessionStartStatus::kPending) {
      return &record;
    }
  }
  return nullptr;
}

}  // namespace stream_transport
