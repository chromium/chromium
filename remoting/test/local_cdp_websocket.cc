// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/local_cdp_websocket.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "net/base/address_list.h"
#include "net/base/io_buffer.h"
#include "net/base/ip_address.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/log/net_log_source.h"
#include "net/server/web_socket_encoder.h"
#include "net/server/web_socket_parse_result.h"
#include "net/socket/tcp_client_socket.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/websockets/websocket_handshake_challenge.h"

namespace remoting::test {

namespace {

constexpr size_t kReadChunkSize = 64 * 1024;
constexpr size_t kMaxHandshakeHeaderBytes = 16 * 1024;

int GenerateMaskingKey() {
  return base::RandIntInclusive(1, std::numeric_limits<int>::max());
}

bool ValidateHandshakeResponse(std::string_view raw_headers_block,
                               std::string_view sec_key) {
  const std::string assembled =
      net::HttpUtil::AssembleRawHeaders(raw_headers_block);
  auto headers = base::MakeRefCounted<net::HttpResponseHeaders>(assembled);
  if (headers->response_code() != 101) {
    LOG(ERROR) << "DevTools WebSocket handshake rejected with HTTP "
               << headers->response_code() << ".";
    return false;
  }

  const std::optional<std::string> upgrade =
      headers->GetNormalizedHeader("Upgrade");
  if (!upgrade.has_value() ||
      !base::EqualsCaseInsensitiveASCII(*upgrade, "websocket")) {
    LOG(ERROR) << "DevTools WebSocket handshake missing Upgrade: websocket.";
    return false;
  }

  if (!headers->HasHeaderValue("Connection", "Upgrade")) {
    LOG(ERROR) << "DevTools WebSocket handshake missing Connection: Upgrade.";
    return false;
  }

  const std::optional<std::string> accept =
      headers->GetNormalizedHeader("Sec-WebSocket-Accept");
  const std::string expected_accept = net::ComputeSecWebSocketAccept(sec_key);
  if (!accept.has_value() || *accept != expected_accept) {
    LOG(ERROR) << "DevTools WebSocket handshake Sec-WebSocket-Accept mismatch.";
    return false;
  }

  if (headers->HasHeader("Sec-WebSocket-Extensions") ||
      headers->HasHeader("Sec-WebSocket-Protocol")) {
    LOG(ERROR) << "DevTools WebSocket handshake returned unrequested "
                  "extensions or subprotocol.";
    return false;
  }

  return true;
}

}  // namespace

LocalCdpWebSocket::LocalCdpWebSocket() = default;

LocalCdpWebSocket::~LocalCdpWebSocket() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_net_op_) << "LocalCdpWebSocket destroyed during pending IO.";
  Close();
}

bool LocalCdpWebSocket::Connect(uint16_t port,
                                std::string_view ws_path,
                                base::TimeDelta timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_net_op_) {
    LOG(ERROR) << "Rejecting re-entrant Connect() during pending WebSocket IO.";
    return false;
  }

  if (!ws_path.starts_with('/') ||
      ws_path.find_first_of("\r\n ") != std::string_view::npos) {
    LOG(ERROR) << "Invalid DevTools WebSocket path: '" << ws_path << "'.";
    return false;
  }

  Close();
  base::AutoReset<bool> in_op(&in_net_op_, true);
  const base::TimeTicks deadline = base::TimeTicks::Now() + timeout;

  net::AddressList addresses = net::AddressList::CreateFromIPAddress(
      net::IPAddress::IPv4Localhost(), port);
  socket_ = std::make_unique<net::TCPClientSocket>(
      addresses, /*socket_performance_watcher=*/nullptr,
      /*network_quality_estimator=*/nullptr, /*net_log=*/nullptr,
      net::NetLogSource(), net::handles::kInvalidNetworkHandle);

  const int connect_rv = RunNetOp(
      [&](net::CompletionOnceCallback cb) {
        return socket_->Connect(std::move(cb));
      },
      deadline);
  if (connect_rv != net::OK) {
    LOG(ERROR) << "TCP connect to 127.0.0.1:" << port
               << " failed: " << net::ErrorToShortString(connect_rv);
    CloseInternal();
    return false;
  }

  std::array<uint8_t, 16> key_bytes{};
  base::RandBytes(key_bytes);
  const std::string sec_key = base::Base64Encode(key_bytes);
  const std::string request = base::StringPrintf(
      "GET %.*s HTTP/1.1\r\n"
      "Host: 127.0.0.1:%u\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Key: %s\r\n"
      "Sec-WebSocket-Version: 13\r\n\r\n",
      static_cast<int>(ws_path.size()), ws_path.data(),
      static_cast<unsigned>(port), sec_key.c_str());

  if (!SendAll(base::as_byte_span(request), deadline)) {
    CloseInternal();
    return false;
  }

  std::string header_buf;
  size_t search_from = 0;
  auto read_buf =
      base::MakeRefCounted<net::IOBufferWithSize>(kMaxHandshakeHeaderBytes + 1);
  while (true) {
    const size_t header_end = header_buf.find("\r\n\r\n", search_from);
    if (header_end != std::string::npos) {
      if (header_end + 4 > kMaxHandshakeHeaderBytes) {
        LOG(ERROR)
            << "WebSocket handshake response exceeded maximum header size.";
        CloseInternal();
        return false;
      }
      if (!ValidateHandshakeResponse(
              std::string_view(header_buf).substr(0, header_end + 4),
              sec_key)) {
        CloseInternal();
        return false;
      }
      encoder_ =
          net::WebSocketEncoder::CreateClient(/*response_extensions=*/"");
      if (!encoder_) {
        CloseInternal();
        return false;
      }
      std::string_view leftover =
          std::string_view(header_buf).substr(header_end + 4);
      if (!leftover.empty() &&
          (!ProcessIncomingBytes(leftover) || !FlushPendingPongs(deadline))) {
        CloseInternal();
        return false;
      }
      if (!IsConnected()) {
        CloseInternal();
        return false;
      }
      return true;
    }

    if (header_buf.size() >= kMaxHandshakeHeaderBytes) {
      LOG(ERROR)
          << "WebSocket handshake response exceeded maximum header size.";
      CloseInternal();
      return false;
    }

    const int max_read =
        static_cast<int>(kMaxHandshakeHeaderBytes - header_buf.size() + 1);
    const int n = RunNetOp(
        [&](net::CompletionOnceCallback cb) {
          return socket_->Read(read_buf.get(), max_read, std::move(cb));
        },
        deadline);
    if (n <= 0) {
      CloseInternal();
      return false;
    }
    const size_t prev_size = header_buf.size();
    header_buf.append(
        base::as_string_view(read_buf->first(static_cast<size_t>(n))));
    search_from = prev_size >= 3 ? prev_size - 3 : 0;
  }
}

void LocalCdpWebSocket::Close() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_net_op_) {
    LOG(ERROR) << "Rejecting re-entrant Close() during pending WebSocket IO.";
    return;
  }
  CloseInternal();
}

bool LocalCdpWebSocket::SendText(std::string_view message,
                                 base::TimeTicks deadline) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_net_op_) {
    LOG(ERROR)
        << "Rejecting re-entrant SendText() during pending WebSocket IO.";
    return false;
  }
  if (!socket_ || !encoder_ || peer_closed_) {
    return false;
  }
  base::AutoReset<bool> in_op(&in_net_op_, true);
  std::string encoded;
  encoder_->EncodeTextFrame(message, GenerateMaskingKey(), &encoded);
  if (!SendAll(base::as_byte_span(encoded), deadline)) {
    CloseInternal();
    return false;
  }
  return true;
}

bool LocalCdpWebSocket::RecvText(base::TimeTicks deadline,
                                 std::string& out_message) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  out_message.clear();
  if (in_net_op_) {
    LOG(ERROR)
        << "Rejecting re-entrant RecvText() during pending WebSocket IO.";
    return false;
  }
  base::AutoReset<bool> in_op(&in_net_op_, true);

  scoped_refptr<net::IOBufferWithSize> read_buf;
  while (true) {
    if (!completed_text_messages_.empty()) {
      out_message = std::move(completed_text_messages_.front());
      completed_text_messages_.pop_front();
      return true;
    }
    if (peer_closed_ || !socket_ || !encoder_) {
      CloseInternal();
      return false;
    }

    if (!read_buf) {
      read_buf = base::MakeRefCounted<net::IOBufferWithSize>(kReadChunkSize);
    }
    const int n = RunNetOp(
        [&](net::CompletionOnceCallback cb) {
          return socket_->Read(read_buf.get(), read_buf->size(), std::move(cb));
        },
        deadline);
    if (n <= 0) {
      CloseInternal();
      return false;
    }
    if (!ProcessIncomingBytes(
            base::as_string_view(read_buf->first(static_cast<size_t>(n)))) ||
        !FlushPendingPongs(deadline)) {
      CloseInternal();
      return false;
    }
  }
}

bool LocalCdpWebSocket::IsConnected() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return socket_ != nullptr && encoder_ != nullptr && !peer_closed_;
}

void LocalCdpWebSocket::CloseInternal() {
  socket_.reset();
  encoder_.reset();
  recv_buffer_.clear();
  completed_text_messages_.clear();
  pending_pongs_.clear();
  peer_closed_ = false;
}

template <typename StartOp>
int LocalCdpWebSocket::RunNetOp(StartOp start_op, base::TimeTicks deadline) {
  if (!socket_) {
    return net::ERR_SOCKET_NOT_CONNECTED;
  }
  const base::TimeDelta remaining = deadline - base::TimeTicks::Now();
  if (!remaining.is_positive()) {
    LOG(ERROR) << "DevTools WebSocket operation deadline already expired.";
    CloseInternal();
    return net::ERR_TIMED_OUT;
  }

  std::optional<int> async_result;
  base::RunLoop loop(base::RunLoop::Type::kNestableTasksAllowed);
  const int rv = start_op(base::BindOnce(
      [](std::optional<int>* out, base::OnceClosure quit, int res) {
        *out = res;
        std::move(quit).Run();
      },
      base::Unretained(&async_result), loop.QuitClosure()));
  if (rv != net::ERR_IO_PENDING) {
    return rv;
  }

  base::OneShotTimer timer;
  timer.Start(FROM_HERE, remaining, loop.QuitClosure());
  loop.Run();
  if (!async_result.has_value()) {
    // Destroy `socket_` before `async_result` leaves scope so the cancelled
    // `CompletionOnceCallback` cannot run later.
    LOG(ERROR) << "DevTools WebSocket IO operation timed out.";
    CloseInternal();
    return net::ERR_TIMED_OUT;
  }
  return *async_result;
}

bool LocalCdpWebSocket::SendAll(base::span<const uint8_t> data,
                                base::TimeTicks deadline) {
  if (data.empty()) {
    return true;
  }
  auto base_buf = base::MakeRefCounted<net::IOBufferWithSize>(data.size());
  base_buf->span().copy_from(data);
  auto drainable = base::MakeRefCounted<net::DrainableIOBuffer>(
      std::move(base_buf), data.size());
  while (drainable->BytesRemaining() > 0) {
    const int n = RunNetOp(
        [&](net::CompletionOnceCallback cb) {
          return socket_->Write(drainable.get(), drainable->BytesRemaining(),
                                std::move(cb), TRAFFIC_ANNOTATION_FOR_TESTS);
        },
        deadline);
    if (n <= 0) {
      return false;
    }
    drainable->DidConsume(n);
  }
  return true;
}

bool LocalCdpWebSocket::ProcessIncomingBytes(std::string_view data) {
  recv_buffer_.append(data);
  while (!recv_buffer_.empty()) {
    int bytes_consumed = 0;
    std::string payload;
    const net::WebSocketParseResult result =
        encoder_->DecodeFrame(recv_buffer_, &bytes_consumed, &payload);
    if (result == net::WebSocketParseResult::FRAME_INCOMPLETE) {
      return true;
    }
    if (result == net::WebSocketParseResult::FRAME_ERROR) {
      LOG(ERROR) << "DevTools WebSocket received invalid or unsupported frame.";
      return false;
    }
    recv_buffer_.erase(0, static_cast<size_t>(bytes_consumed));
    switch (result) {
      case net::WebSocketParseResult::FRAME_OK_FINAL:
        completed_text_messages_.push_back(std::move(payload));
        break;
      case net::WebSocketParseResult::FRAME_OK_MIDDLE:
        break;
      case net::WebSocketParseResult::FRAME_PING:
        pending_pongs_.push_back(std::move(payload));
        break;
      case net::WebSocketParseResult::FRAME_PONG:
        break;
      case net::WebSocketParseResult::FRAME_CLOSE:
        peer_closed_ = true;
        return true;
      case net::WebSocketParseResult::FRAME_INCOMPLETE:
      case net::WebSocketParseResult::FRAME_ERROR:
        break;
    }
  }
  return true;
}

bool LocalCdpWebSocket::FlushPendingPongs(base::TimeTicks deadline) {
  while (!pending_pongs_.empty()) {
    std::string pong_payload = std::move(pending_pongs_.front());
    pending_pongs_.pop_front();
    std::string encoded;
    encoder_->EncodePongFrame(pong_payload, GenerateMaskingKey(), &encoded);
    if (!SendAll(base::as_byte_span(encoded), deadline)) {
      return false;
    }
  }
  if (peer_closed_ && socket_ && encoder_) {
    std::string encoded;
    encoder_->EncodeCloseFrame(/*frame=*/"", GenerateMaskingKey(), &encoded);
    std::ignore = SendAll(base::as_byte_span(encoded), deadline);
  }
  return true;
}

}  // namespace remoting::test
