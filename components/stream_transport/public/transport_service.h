// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_PUBLIC_TRANSPORT_SERVICE_H_
#define COMPONENTS_STREAM_TRANSPORT_PUBLIC_TRANSPORT_SERVICE_H_

#include <string_view>

#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/stream_transport/public/common.h"
#include "url/gurl.h"

namespace google::protobuf {
class MessageLite;
}  // namespace google::protobuf

namespace stream_transport {

class ClientSessionStartRecorder;
class SessionStreamRecorderFactory;
class TransportChannel;
class TransportSession;

// Embedder-supplied configuration for `TransportService` (passed to
// `CreateTransportService()` in `//components/stream_transport/public:factory`)
// so the transport does not depend on any of its clients' features or flags.
struct TransportServiceConfig {
  TransportServiceConfig();
  TransportServiceConfig(const TransportServiceConfig&);
  TransportServiceConfig& operator=(const TransportServiceConfig&);
  TransportServiceConfig(TransportServiceConfig&&);
  TransportServiceConfig& operator=(TransportServiceConfig&&);
  ~TransportServiceConfig();

  // The WatchSessions endpoint that the downstream stream connects to.
  GURL watch_sessions_endpoint;

  // The SendSessionMessage endpoint that upstream messages are POSTed to.
  GURL send_session_message_endpoint;

  // Whether to record every session's messages for
  // chrome://browser-actuator-internals. Recording costs memory, so it should
  // only be on while that page is enabled.
  bool record_sessions = false;
};

// The per-profile owner of the bi-directional transport between Chrome and the
// server: one `TransportChannel` (the downstream stream plus upstream requests)
// and the sessions multiplexed over it.
//
// Features use the transport by registering a `TransportHandlerFactory` for
// their `PayloadType` with `GetChannel()->GetHandlerFactoryRegistry()`, and
// unregistering it before they shut down. The service knows nothing about its
// clients.
//
// Lives on the UI thread. Created by `TransportServiceFactory` in //chrome.
class TransportService : public KeyedService {
 public:
  using StartClientSessionCallback = base::OnceCallback<void(
      base::expected<TransportSession*, StartClientSessionError>)>;

  ~TransportService() override;

  TransportService(const TransportService&) = delete;
  TransportService& operator=(const TransportService&) = delete;

  // Returns the channel, or nullptr if the channel is disabled by
  // `kBrowserActuatorChannelEnabled`.
  virtual TransportChannel* GetChannel() = 0;

  // Legacy low-level entry point for creating a session (used by FCM push).
  // Returns nullptr if there is no channel, the session already exists, or the
  // session cannot be created.
  // TODO(crbug.com/582815776): Migrate FCM onto `WakeSession()` and retire
  // `CreateSession()`.
  virtual TransportSession* CreateSession(std::string_view session_id,
                                          InitIngressSource ingress_source) = 0;

  // Returns the session for `session_id`, or nullptr if there is none.
  virtual TransportSession* GetSession(std::string_view session_id) = 0;

  // Attaches a server-initiated session synchronously (joining `WatchSessions`
  // immediately and emitting `StartSessionAck`).
  //
  // Checks that `session_id` is a non-empty valid UTF-8 string of at most 128
  // bytes, verifies channel availability and a signed-in primary account, and
  // evicts expired idle sessions before looking up `session_id`. If an active
  // session already exists, returns it without emitting another
  // `StartSessionAck` or refreshing its idle timeout. Otherwise checks active
  // session capacity, creates a new session attributed to `ingress_source`, and
  // dispatches `ControlCommand::StartSession` (which emits `StartSessionAck`).
  //
  // `ingress_source` must not be `InitIngressSource::kLocalChromeIngest`,
  // which is reserved for client-initiated sessions via
  // `StartClientSession()`.
  //
  // Returns the active or newly created `TransportSession*` (owned by
  // `TransportService`), or `nullptr` if `session_id` is empty, not valid
  // UTF-8, or exceeds 128 bytes, no signed-in primary account or channel is
  // available, the active session limit is reached, or a re-entrant callback
  // destroys the session or channel.
  virtual TransportSession* WakeSession(std::string_view session_id,
                                        InitIngressSource ingress_source) = 0;

  // Handles a server `ReconnectSession` wake for `session_id`.
  //
  // Validates `session_id`, channel availability, and a signed-in primary
  // account, then evicts expired idle sessions. When `session_id` is active
  // locally, dispatches `ControlCommand::ReconnectSession` (emitting
  // `ReconnectSessionAck` while preserving `last_seen_sequence_number`) and
  // reconnects `WatchSessions` from the session's live resume position. When
  // `session_id` is absent, sends a fire-and-forget unregistered
  // `ControlCommand::CloseSession` with `client_sequence_number = 0` without
  // creating a local session or opening `WatchSessions`.
  virtual void ReconnectSession(std::string_view session_id) = 0;

  // Starts a client-initiated session asynchronously (waits for sequence-1 HTTP
  // 2xx acknowledgement before registering the session and joining
  // `WatchSessions`).
  //
  // Synchronously returns a pending `TransportSession*` handle while
  // dispatching `message` upstream as client sequence 1, or returns `nullptr`
  // synchronously (posting `kChannelUnavailable` or the validation error
  // asynchronously to `callback`) if the channel is disabled, unavailable, or
  // local pre-flight checks fail. While pending, `GetSession(session_id)`
  // returns `nullptr` until server acknowledgement graduates the session.
  //
  // Calling `Close()` on the returned pending `TransportSession*` before
  // `callback` runs cancels the in-flight start, suppresses `callback`, and
  // tears down any server session if sequence 1 already succeeded.
  //
  // The returned pending `TransportSession*` handle is destroyed immediately
  // when `callback` finishes executing (including `kChannelUnavailable`
  // delivered on channel teardown or account reset) or when `Close()`
  // completes. Callers holding `raw_ptr<TransportSession>` must clear or
  // overwrite it inside `callback` and before calling `Close()`.
  //
  // Outbound messages sent via `SendUpstreamMessage()` on the pending
  // `TransportSession*` are buffered in Chrome memory (up to a bounded limit,
  // returning `kBufferFull` if exceeded) until the server handshake finishes.
  // Once sequence 1 is acknowledged by the server, the pending session
  // graduates into a matured `TransportSession` registered on the downstream
  // stream, flushes buffered messages in FIFO order, and invokes `callback`
  // asynchronously on the UI sequence with the matured `TransportSession*` (or
  // a `StartClientSessionError` on failure, dropping any buffered messages).
  virtual TransportSession* StartClientSession(
      std::string_view session_id,
      PayloadType payload_type,
      const google::protobuf::MessageLite& message,
      StartClientSessionCallback callback) = 0;

  // Returns the recorder of every session's messages, used by
  // chrome://browser-actuator-internals, or nullptr if recording is off.
  virtual SessionStreamRecorderFactory* GetStreamRecorderFactory() = 0;

  // Returns the recorder of client-initiated session start attempts (`seq=1`
  // before stream registration), used by chrome://browser-actuator-internals,
  // or nullptr if recording is off.
  virtual ClientSessionStartRecorder* GetClientSessionStartRecorder() = 0;

 protected:
  TransportService();
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_PUBLIC_TRANSPORT_SERVICE_H_
