// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_LOCAL_CDP_WEBSOCKET_H_
#define REMOTING_TEST_LOCAL_CDP_WEBSOCKET_H_

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"

namespace net {
class TCPClientSocket;
class WebSocketEncoder;
}  // namespace net

namespace remoting::test {

// Localhost RFC 6455 WebSocket client built on `net::TCPClientSocket` and
// `net::WebSocketEncoder` for driving Chromium DevTools Protocol (CDP).
//
// Must be used on a single sequence running an IO message pump
// (`base::test::TaskEnvironment::MainThreadType::IO`). Synchronous operations
// pump a nestable `base::RunLoop` so IO callbacks can complete. Re-entrant
// calls while an IO operation is already in flight are rejected (`Connect`,
// `SendText`, and `RecvText` return `false`; `Close` is a no-op) without
// disrupting the active operation or closing the socket.
//
// Methods are virtual to support fake transport injection in `LocalCdpClient`
// unit tests.
class LocalCdpWebSocket {
 public:
  static constexpr base::TimeDelta kDefaultHandshakeTimeout = base::Seconds(10);

  LocalCdpWebSocket();
  LocalCdpWebSocket(const LocalCdpWebSocket&) = delete;
  LocalCdpWebSocket& operator=(const LocalCdpWebSocket&) = delete;
  virtual ~LocalCdpWebSocket();

  // Connects to `127.0.0.1:port` and performs an RFC 6455 upgrade on `ws_path`
  // (which must start with '/' and contain no CR/LF or spaces). Closes any
  // existing connection first. Returns false and resets socket state on
  // timeout, handshake validation failure, or immediate peer close.
  virtual bool Connect(uint16_t port,
                       std::string_view ws_path,
                       base::TimeDelta timeout);

  // Closes the socket and clears all buffered frames/messages. No-op if called
  // re-entrantly during an in-flight IO operation.
  virtual void Close();

  // Encodes and writes a masked text frame before absolute `deadline`.
  // Returns false and closes the connection on IO error or timeout (including
  // if `deadline` is already in the past).
  virtual bool SendText(std::string_view message, base::TimeTicks deadline);

  // Returns the next queued text message, or reads from the socket until one
  // arrives or `deadline` expires. Automatically responds to server PINGs and
  // echoes a CLOSE frame on peer close. Returns false and closes the
  // connection on peer close, protocol error, or timeout (including an
  // already-past `deadline`, or if flushing a pending pong/close fails, which
  // also drops any remaining buffered messages).
  virtual bool RecvText(base::TimeTicks deadline, std::string& out_message);

  // Returns true while the WebSocket handshake succeeded and neither side has
  // closed the connection.
  virtual bool IsConnected() const;

 private:
  template <typename StartOp>
  int RunNetOp(StartOp start_op, base::TimeTicks deadline);

  bool SendAll(base::span<const uint8_t> data, base::TimeTicks deadline);
  bool ProcessIncomingBytes(std::string_view data);
  bool FlushPendingPongs(base::TimeTicks deadline);
  void CloseInternal();

  SEQUENCE_CHECKER(sequence_checker_);
  std::unique_ptr<net::TCPClientSocket> socket_;
  std::unique_ptr<net::WebSocketEncoder> encoder_;
  std::string recv_buffer_;
  std::deque<std::string> completed_text_messages_;
  std::deque<std::string> pending_pongs_;
  bool peer_closed_ = false;
  bool in_net_op_ = false;
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_LOCAL_CDP_WEBSOCKET_H_
