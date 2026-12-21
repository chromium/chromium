// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/local_cdp_websocket.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "net/base/io_buffer.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/log/net_log_source.h"
#include "net/socket/stream_socket.h"
#include "net/socket/tcp_server_socket.h"
#include "net/test/embedded_test_server/create_websocket_handler.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/websocket_connection.h"
#include "net/test/embedded_test_server/websocket_handler.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/websockets/websocket_handshake_challenge.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::test {

namespace {

constexpr std::string_view kWsPath = "/ws/test";
constexpr std::string_view kBadAcceptPath = "/ws/bad-accept";
constexpr std::string_view kUnexpectedExtPath = "/ws/unexpected-ext";

bool ConnectWithDefaultTimeout(LocalCdpWebSocket& ws,
                               uint16_t port,
                               std::string_view ws_path) {
  return ws.Connect(port, ws_path, LocalCdpWebSocket::kDefaultHandshakeTimeout);
}

std::string ExtractSecWebSocketKey(std::string_view request) {
  constexpr std::string_view kPrefix = "Sec-WebSocket-Key: ";
  const size_t start = request.find(kPrefix);
  if (start == std::string_view::npos) {
    return "";
  }
  const size_t value_start = start + kPrefix.size();
  const size_t end = request.find("\r\n", value_start);
  if (end == std::string_view::npos) {
    return "";
  }
  return std::string(request.substr(value_start, end - value_start));
}

// Minimal single-connection loopback TCP server on the current IO sequence
// that reads an HTTP upgrade request and writes the full response in one
// socket Write() call (enabling deterministic coalesced-frame and oversized
// handshake tests).
class RawLoopbackHandshakeServer {
 public:
  using ResponseBuilder =
      base::OnceCallback<std::string(std::string_view request)>;

  RawLoopbackHandshakeServer()
      : server_socket_(/*net_log=*/nullptr, net::NetLogSource()) {}

  bool Start(ResponseBuilder response_builder) {
    response_builder_ = std::move(response_builder);
    const int listen_rv = server_socket_.Listen(
        net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), /*backlog=*/1,
        /*ipv6_only=*/std::nullopt);
    if (listen_rv != net::OK) {
      return false;
    }
    net::IPEndPoint addr;
    if (server_socket_.GetLocalAddress(&addr) != net::OK) {
      return false;
    }
    port_ = addr.port();
    const int accept_rv = server_socket_.Accept(
        &client_socket_, base::BindOnce(&RawLoopbackHandshakeServer::OnAccept,
                                        base::Unretained(this)));
    if (accept_rv == net::OK) {
      OnAccept(net::OK);
    } else if (accept_rv != net::ERR_IO_PENDING) {
      return false;
    }
    return true;
  }

  uint16_t port() const { return port_; }

 private:
  void OnAccept(int rv) {
    if (rv != net::OK || !client_socket_) {
      return;
    }
    read_buf_ = base::MakeRefCounted<net::IOBufferWithSize>(4096);
    DoRead();
  }

  void DoRead() {
    while (true) {
      const int rv = client_socket_->Read(
          read_buf_.get(), read_buf_->size(),
          base::BindOnce(&RawLoopbackHandshakeServer::OnRead,
                         base::Unretained(this)));
      if (rv == net::ERR_IO_PENDING) {
        return;
      }
      if (!HandleReadResult(rv)) {
        return;
      }
    }
  }

  void OnRead(int rv) {
    if (HandleReadResult(rv)) {
      DoRead();
    }
  }

  bool HandleReadResult(int rv) {
    if (rv <= 0) {
      return false;
    }
    request_.append(
        base::as_string_view(read_buf_->first(static_cast<size_t>(rv))));
    if (request_.find("\r\n\r\n") == std::string::npos) {
      return true;
    }
    std::string response = std::move(response_builder_).Run(request_);
    auto base_buf =
        base::MakeRefCounted<net::IOBufferWithSize>(response.size());
    base_buf->span().copy_from(base::as_byte_span(response));
    write_buf_ = base::MakeRefCounted<net::DrainableIOBuffer>(
        std::move(base_buf), response.size());
    DoWrite();
    return false;
  }

  void DoWrite() {
    while (write_buf_->BytesRemaining() > 0) {
      const int rv = client_socket_->Write(
          write_buf_.get(), write_buf_->BytesRemaining(),
          base::BindOnce(&RawLoopbackHandshakeServer::OnWrite,
                         base::Unretained(this)),
          TRAFFIC_ANNOTATION_FOR_TESTS);
      if (rv == net::ERR_IO_PENDING) {
        return;
      }
      if (rv <= 0) {
        return;
      }
      write_buf_->DidConsume(rv);
    }
  }

  void OnWrite(int rv) {
    if (rv <= 0) {
      return;
    }
    write_buf_->DidConsume(rv);
    DoWrite();
  }

  net::TCPServerSocket server_socket_;
  uint16_t port_ = 0;
  std::unique_ptr<net::StreamSocket> client_socket_;
  scoped_refptr<net::IOBufferWithSize> read_buf_;
  scoped_refptr<net::DrainableIOBuffer> write_buf_;
  std::string request_;
  ResponseBuilder response_builder_;
};

struct TestServerState {
  base::Lock lock;
  std::vector<std::string> pongs_received;
  base::OnceClosure close_received_cb;
  base::OnceClosure send_delayed_reply_cb;
};

class TestEchoWebSocketHandler : public net::test_server::WebSocketHandler {
 public:
  TestEchoWebSocketHandler(
      scoped_refptr<net::test_server::WebSocketConnection> connection,
      TestServerState* state)
      : WebSocketHandler(std::move(connection)), state_(state) {}
  ~TestEchoWebSocketHandler() override = default;

  void OnHandshake(const net::test_server::HttpRequest& request) override {
    if (request.relative_url == kBadAcceptPath) {
      connection()->SetResponseHeader("Sec-WebSocket-Accept",
                                      "invalid-accept-value");
    } else if (request.relative_url == kUnexpectedExtPath) {
      connection()->SetResponseHeader("Sec-WebSocket-Extensions",
                                      "permessage-deflate");
    }
  }

  void OnTextMessage(std::string_view message) override {
    if (message == "PING_THEN_ECHO") {
      connection()->SendPing(base::as_byte_span(std::string_view("ping-42")));
      connection()->SendTextMessage("after-ping");
      return;
    }
    if (message == "CLOSE_NOW") {
      connection()->StartClosingHandshake(1000, "bye");
      return;
    }
    if (message == "SILENT") {
      return;
    }
    if (message == "LARGE_REPLY") {
      connection()->SendTextMessage(std::string(100 * 1024, 'x'));
      return;
    }
    if (message == "TWO_REPLIES") {
      connection()->SendTextMessage("first");
      connection()->SendTextMessage("second");
      return;
    }
    if (message == "FRAGMENTED") {
      // Unmasked server frames: FIN=0 opcode=TEXT "foo", then FIN=1
      // opcode=CONTINUATION "bar".
      static constexpr std::array<uint8_t, 5> kFirstFragment = {0x01, 0x03, 'f',
                                                                'o', 'o'};
      static constexpr std::array<uint8_t, 5> kFinalFragment = {0x80, 0x03, 'b',
                                                                'a', 'r'};
      connection()->SendRaw(kFirstFragment);
      connection()->SendRaw(kFinalFragment);
      return;
    }
    if (message == "BINARY_REPLY") {
      static constexpr std::array<uint8_t, 3> kBytes = {0x01, 0x02, 0x03};
      connection()->SendBinaryMessage(kBytes);
      return;
    }
    if (message == "ARM") {
      {
        base::AutoLock lock(state_->lock);
        state_->send_delayed_reply_cb = base::BindPostTaskToCurrentDefault(
            base::BindOnce(&TestEchoWebSocketHandler::SendDelayedReply,
                           weak_factory_.GetWeakPtr()));
      }
      connection()->SendTextMessage("armed");
      return;
    }
    connection()->SendTextMessage(message);
  }

  void OnPong(base::span<const uint8_t> payload) override {
    base::AutoLock lock(state_->lock);
    state_->pongs_received.emplace_back(base::as_string_view(payload));
  }

  void OnClosingHandshake(std::optional<uint16_t> code,
                          std::string_view message) override {
    closing_ = true;
    base::OnceClosure cb;
    {
      base::AutoLock lock(state_->lock);
      cb = std::move(state_->close_received_cb);
    }
    if (cb) {
      std::move(cb).Run();
    }
    WebSocketHandler::OnClosingHandshake(code, message);
  }

 private:
  void SendDelayedReply() {
    if (!closing_) {
      connection()->SendTextMessage("delayed-ok");
    }
  }

  raw_ptr<TestServerState> state_;
  bool closing_ = false;
  base::WeakPtrFactory<TestEchoWebSocketHandler> weak_factory_{this};
};

class LocalCdpWebSocketTest : public testing::Test {
 protected:
  void SetUp() override {
    auto creator = base::BindRepeating(
        [](TestServerState* state,
           scoped_refptr<net::test_server::WebSocketConnection> connection)
            -> std::unique_ptr<net::test_server::WebSocketHandler> {
          return std::make_unique<TestEchoWebSocketHandler>(
              std::move(connection), state);
        },
        base::Unretained(&state_));
    for (std::string_view path :
         {kWsPath, kBadAcceptPath, kUnexpectedExtPath}) {
      server_.RegisterUpgradeRequestHandler(
          net::test_server::CreateWebSocketHandler(path, creator, &server_));
    }
    ASSERT_TRUE(server_.Start());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  TestServerState state_;
  net::EmbeddedTestServer server_{net::EmbeddedTestServer::TYPE_HTTP};
};

TEST_F(LocalCdpWebSocketTest, ConnectsAndEchoesSmallPayload) {
  LocalCdpWebSocket ws;
  EXPECT_FALSE(ws.IsConnected());
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));
  EXPECT_TRUE(ws.IsConnected());

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("hello", deadline));
  std::string reply;
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, "hello");

  ws.Close();
  EXPECT_FALSE(ws.IsConnected());
}

TEST_F(LocalCdpWebSocketTest, ReceivesMultiReadLargePayload) {
  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  const std::string expected_large_payload(100 * 1024, 'x');
  ASSERT_TRUE(ws.SendText("LARGE_REPLY", deadline));
  std::string reply;
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, expected_large_payload);
}

TEST_F(LocalCdpWebSocketTest, QueuesMultipleMessagesAndReassemblesFragments) {
  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("TWO_REPLIES", deadline));
  std::string first;
  std::string second;
  ASSERT_TRUE(ws.RecvText(deadline, first));
  ASSERT_TRUE(ws.RecvText(deadline, second));
  EXPECT_EQ(first, "first");
  EXPECT_EQ(second, "second");

  ASSERT_TRUE(ws.SendText("FRAGMENTED", deadline));
  std::string reassembled;
  ASSERT_TRUE(ws.RecvText(deadline, reassembled));
  EXPECT_EQ(reassembled, "foobar");
}

TEST_F(LocalCdpWebSocketTest, ReceivesMessageBundledWithHandshakeResponse) {
  RawLoopbackHandshakeServer raw_server;
  ASSERT_TRUE(raw_server.Start(
      base::BindOnce([](std::string_view request) -> std::string {
        const std::string key = ExtractSecWebSocketKey(request);
        const std::string accept = net::ComputeSecWebSocketAccept(key);
        std::string response = base::StringPrintf(
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: %s\r\n\r\n",
            accept.c_str());
        // Append an unmasked server text frame ("early-msg") in the same write
        // so Connect() deterministically receives leftover bytes with the 101
        // headers.
        constexpr std::string_view kPayload = "early-msg";
        response.push_back(static_cast<char>(0x81));
        response.push_back(static_cast<char>(kPayload.size()));
        response.append(kPayload);
        return response;
      })));

  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, raw_server.port(), kWsPath));

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  std::string reply;
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, "early-msg");
}

TEST_F(LocalCdpWebSocketTest, RejectsOversizedHandshakeHeaders) {
  RawLoopbackHandshakeServer raw_server;
  ASSERT_TRUE(raw_server.Start(
      base::BindOnce([](std::string_view request) -> std::string {
        const std::string key = ExtractSecWebSocketKey(request);
        const std::string accept = net::ComputeSecWebSocketAccept(key);
        std::string response = base::StringPrintf(
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: %s\r\n"
            "X-Padding: ",
            accept.c_str());
        // Pad to 16 KiB + 1 bytes including the trailing CRLFCRLF so the
        // complete header block arrives in a single Read() and exercises the
        // `header_end + 4 > kMaxHandshakeHeaderBytes` check.
        constexpr size_t kOversizedTotalBytes = 16 * 1024 + 1;
        response.append(kOversizedTotalBytes - response.size() - 4, 'a');
        response.append("\r\n\r\n");
        return response;
      })));

  LocalCdpWebSocket ws;
  EXPECT_FALSE(ConnectWithDefaultTimeout(ws, raw_server.port(), kWsPath));
  EXPECT_FALSE(ws.IsConnected());
}

TEST_F(LocalCdpWebSocketTest, RespondsToServerPingBeforeDeliveringText) {
  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("PING_THEN_ECHO", deadline));
  std::string reply;
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, "after-ping");

  // Perform a follow-up round-trip so the server thread has processed the pong
  // sent ahead of the second message.
  ASSERT_TRUE(ws.SendText("flush", deadline));
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, "flush");

  base::AutoLock lock(state_.lock);
  ASSERT_EQ(state_.pongs_received.size(), 1u);
  EXPECT_EQ(state_.pongs_received[0], "ping-42");
}

TEST_F(LocalCdpWebSocketTest, RejectsInvalidHandshakesAndClosedPort) {
  LocalCdpWebSocket ws;
  EXPECT_FALSE(
      ConnectWithDefaultTimeout(ws, server_.port(), "/does-not-exist"));
  EXPECT_FALSE(ws.IsConnected());

  EXPECT_FALSE(ConnectWithDefaultTimeout(ws, server_.port(), kBadAcceptPath));
  EXPECT_FALSE(ws.IsConnected());

  EXPECT_FALSE(
      ConnectWithDefaultTimeout(ws, server_.port(), kUnexpectedExtPath));
  EXPECT_FALSE(ws.IsConnected());

  EXPECT_FALSE(
      ConnectWithDefaultTimeout(ws, server_.port(), "no-leading-slash"));
  EXPECT_FALSE(
      ConnectWithDefaultTimeout(ws, server_.port(), "/bad\r\nHeader: x"));

  const uint16_t closed_port = server_.port();
  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());
  EXPECT_FALSE(ConnectWithDefaultTimeout(ws, closed_port, kWsPath));
  EXPECT_FALSE(ws.IsConnected());
}

TEST_F(LocalCdpWebSocketTest, HandlesPeerCloseWithCloseEchoAndReconnects) {
  base::test::TestFuture<void> close_echo_received;
  {
    base::AutoLock lock(state_.lock);
    state_.close_received_cb = close_echo_received.GetSequenceBoundCallback();
  }

  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));
  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("CLOSE_NOW", deadline));

  std::string reply;
  EXPECT_FALSE(ws.RecvText(deadline, reply));
  EXPECT_FALSE(ws.IsConnected());
  EXPECT_TRUE(close_echo_received.Wait());
  EXPECT_FALSE(ws.SendText("after-close", deadline));

  // Reconnecting the same instance resets internal encoder/parser state.
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));
  ASSERT_TRUE(ws.SendText("reconnected", deadline));
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, "reconnected");
}

TEST_F(LocalCdpWebSocketTest, RejectsBinaryFrameWithFrameError) {
  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("BINARY_REPLY", deadline));
  std::string reply;
  EXPECT_FALSE(ws.RecvText(deadline, reply));
  EXPECT_FALSE(ws.IsConnected());
}

TEST_F(LocalCdpWebSocketTest, TimeoutClosesSocketAndAllowsReconnect) {
  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));

  const base::TimeTicks send_deadline =
      base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("SILENT", send_deadline));

  const base::TimeTicks short_deadline =
      base::TimeTicks::Now() + base::Milliseconds(60);
  std::string reply;
  EXPECT_FALSE(ws.RecvText(short_deadline, reply));
  EXPECT_GE(base::TimeTicks::Now(), short_deadline);
  EXPECT_FALSE(ws.IsConnected());

  // Pump one turn on the current sequence to verify cancelling the pending
  // socket read left no dangling callbacks, then reconnect and round-trip.
  base::RunLoop turn;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                           turn.QuitClosure());
  turn.Run();
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));
  const base::TimeTicks reconnect_deadline =
      base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("after-timeout", reconnect_deadline));
  ASSERT_TRUE(ws.RecvText(reconnect_deadline, reply));
  EXPECT_EQ(reply, "after-timeout");
}

TEST_F(LocalCdpWebSocketTest,
       RejectsReentrantSendRecvAndCloseWithoutBreakingOuterRead) {
  LocalCdpWebSocket ws;
  ASSERT_TRUE(ConnectWithDefaultTimeout(ws, server_.port(), kWsPath));

  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(5);
  ASSERT_TRUE(ws.SendText("ARM", deadline));
  std::string armed_reply;
  ASSERT_TRUE(ws.RecvText(deadline, armed_reply));
  ASSERT_EQ(armed_reply, "armed");

  // Schedule a task that runs inside `ws.RecvText()`'s nested RunLoop, attempts
  // re-entrant SendText/RecvText/Close calls, and only afterwards tells the
  // server to send the outer reply. This eliminates wall-clock races.
  bool reentrant_task_ran = false;
  bool reentrant_send_ok = true;
  bool reentrant_recv_ok = true;
  bool connected_after_reentrant_close = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](LocalCdpWebSocket* socket, TestServerState* state,
             base::TimeTicks dl, bool* task_ran, bool* send_ok, bool* recv_ok,
             bool* still_connected) {
            *task_ran = true;
            *send_ok = socket->SendText("reentrant", dl);
            std::string ignored;
            *recv_ok = socket->RecvText(dl, ignored);
            socket->Close();
            *still_connected = socket->IsConnected();

            base::OnceClosure send_delayed_reply;
            {
              base::AutoLock lock(state->lock);
              send_delayed_reply = std::move(state->send_delayed_reply_cb);
            }
            ASSERT_TRUE(send_delayed_reply);
            std::move(send_delayed_reply).Run();
          },
          &ws, &state_, deadline, &reentrant_task_ran, &reentrant_send_ok,
          &reentrant_recv_ok, &connected_after_reentrant_close));

  std::string reply;
  ASSERT_TRUE(ws.RecvText(deadline, reply));
  EXPECT_EQ(reply, "delayed-ok");
  EXPECT_TRUE(reentrant_task_ran);
  EXPECT_FALSE(reentrant_send_ok);
  EXPECT_FALSE(reentrant_recv_ok);
  EXPECT_TRUE(connected_after_reentrant_close);
  EXPECT_TRUE(ws.IsConnected());
}

}  // namespace

}  // namespace remoting::test
