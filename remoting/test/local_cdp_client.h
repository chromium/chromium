// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_LOCAL_CDP_CLIENT_H_
#define REMOTING_TEST_LOCAL_CDP_CLIENT_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string_view>

#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/values.h"

namespace remoting::test {

class LocalCdpWebSocket;

// Synchronous Chromium DevTools Protocol (CDP) JSON-RPC client layered over
// `LocalCdpWebSocket`.
//
// Must be used on a single sequence (with an IO message pump when backed by
// the default `LocalCdpWebSocket`). Only one CDP operation may be in flight at
// a time: re-entrant calls to `Connect`, `Call`, or `WaitForEvent` return
// failure, and re-entrant `Close` is a no-op, without disturbing the active
// call. Stale responses for non-matching request IDs are logged and dropped,
// and buffered events are bounded to `kMaxBufferedEvents`.
class LocalCdpClient {
 public:
  static constexpr base::TimeDelta kDefaultConnectTimeout = base::Seconds(10);
  static constexpr base::TimeDelta kDefaultTimeout = base::Seconds(15);
  static constexpr size_t kMaxBufferedEvents = 1000;

  LocalCdpClient();
  // Test constructor injecting a custom `LocalCdpWebSocket` transport.
  explicit LocalCdpClient(std::unique_ptr<LocalCdpWebSocket> websocket);
  LocalCdpClient(const LocalCdpClient&) = delete;
  LocalCdpClient& operator=(const LocalCdpClient&) = delete;
  ~LocalCdpClient();

  bool Connect(uint16_t port,
               std::string_view ws_path,
               base::TimeDelta timeout = kDefaultConnectTimeout);

  // Closes the underlying transport and drops buffered events. No-op if called
  // re-entrantly during an in-flight CDP operation.
  void Close();

  // Sends a CDP JSON-RPC command and waits up to `timeout` for the matching
  // response. When `session_id` is empty, sends a browser-level command (omits
  // `sessionId`). Returns the `result` dictionary (or an empty dict if omitted)
  // on success, or `std::nullopt` on transport error, timeout, reentrancy, or
  // CDP `error` response.
  std::optional<base::DictValue> Call(
      std::string_view method,
      base::DictValue params = {},
      std::string_view session_id = {},
      base::TimeDelta timeout = kDefaultTimeout);

  // Waits up to `timeout` for a CDP event matching `method`. Unlike `Call`, an
  // empty `session_id` acts as a wildcard matching events from any session (or
  // browser-level events without a `sessionId`). Already-buffered events are
  // checked before checking the deadline or reading from the socket.
  bool WaitForEvent(std::string_view method,
                    std::string_view session_id,
                    base::TimeDelta timeout = kDefaultTimeout);

  // Drops all buffered CDP events. Safe to call even if an operation is in
  // flight because no iterator into `events_` is held across `RecvText`.
  void ClearEvents();

 private:
  void BufferEvent(base::DictValue event);

  SEQUENCE_CHECKER(sequence_checker_);
  std::unique_ptr<LocalCdpWebSocket> ws_;
  int next_id_ = 1;
  bool in_call_ = false;
  bool logged_event_overflow_ = false;
  std::deque<base::DictValue> events_;
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_LOCAL_CDP_CLIENT_H_
