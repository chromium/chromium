// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/sync_websocket_impl.h"

#include <string>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "chrome/test/chromedriver/net/test_http_server.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "chrome/test/chromedriver/net/url_request_context_getter.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

// Collects the messages that the transport thread gives to a CDP session
// handler. The callback owns a reference to the collector. Thus, the collector
// stays valid while the transport thread can run the callback.
class MessageCollector : public base::RefCountedThreadSafe<MessageCollector> {
 public:
  SyncWebSocket::MessageCallback GetCallback() {
    return base::BindRepeating(&MessageCollector::OnMessage, this);
  }

  // Waits until `count` messages are available, then returns all messages.
  std::vector<std::string> WaitForMessages(size_t count) {
    Timeout timeout(base::Minutes(1));
    base::AutoLock lock(lock_);
    while (messages_.size() < count && !timeout.IsExpired()) {
      on_message_.TimedWait(timeout.GetRemainingTime());
    }
    return messages_;
  }

 private:
  friend class base::RefCountedThreadSafe<MessageCollector>;

  ~MessageCollector() = default;

  void OnMessage(std::string message) {
    base::AutoLock lock(lock_);
    messages_.push_back(std::move(message));
    on_message_.Signal();
  }

  base::Lock lock_;
  base::ConditionVariable on_message_{&lock_};
  std::vector<std::string> messages_;
};

class SyncWebSocketImplTest : public testing::Test {
 protected:
  SyncWebSocketImplTest()
      : client_thread_("ClientThread"), long_timeout_(base::Minutes(1)) {}
  ~SyncWebSocketImplTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(client_thread_.StartWithOptions(
        base::Thread::Options(base::MessagePumpType::IO, 0)));
    context_getter_ = new URLRequestContextGetter(client_thread_.task_runner());
    ASSERT_TRUE(server_.Start());
  }

  void TearDown() override { server_.Stop(); }

  Timeout long_timeout() const { return Timeout(long_timeout_); }

  // Call this method before a test destroys `sock` immediately after
  // Connect(). Connect() returns when the IO thread signals an event, but at
  // that time the IO thread is still in WebSocket::OnRead() and still holds a
  // reference to the core of `sock` in the connect callback. If the test
  // destroys `sock` at that time, the IO thread releases the last reference
  // and deletes the WebSocket while WebSocket::OnRead() uses it. This race
  // also exists without the methods under test: see DISABLED_Connect.
  // Send() waits for a task that the IO thread runs after it leaves
  // WebSocket::OnRead(), therefore the destruction is safe after this call.
  void WaitForConnectTaskOnIOThread(SyncWebSocketImpl& sock) {
    ASSERT_TRUE(sock.Send("connected"));
  }

  base::test::SingleThreadTaskEnvironment task_environment;
  base::Thread client_thread_;
  TestHttpServer server_;
  scoped_refptr<URLRequestContextGetter> context_getter_;
  const base::TimeDelta long_timeout_;
};

}  // namespace

TEST_F(SyncWebSocketImplTest, CreateDestroy) {
  SyncWebSocketImpl sock(context_getter_.get());
}

// TODO(crbug.com/40168673) Re-enable test
TEST_F(SyncWebSocketImplTest, DISABLED_Connect) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
}

TEST_F(SyncWebSocketImplTest, ConnectFail) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_FALSE(sock.Connect(GURL("ws://127.0.0.1:33333")));
}

TEST_F(SyncWebSocketImplTest, SendReceive) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_TRUE(sock.Send("hi"));
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("hi", message.c_str());
}

TEST_F(SyncWebSocketImplTest, DetermineRecipient) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  std::string message_for_chromedriver = R"({
        "id": 1,
        "method": "Page.enable"
      })";
  std::string message_not_for_chromedriver = R"({
        "id": -1,
        "method": "Page.enable"
      })";
  sock.Send(message_not_for_chromedriver);
  sock.Send(message_for_chromedriver);
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));

  // Getting message id and method
  std::optional<base::Value> message_value =
      base::JSONReader::Read(message, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(message_value.has_value());
  base::DictValue* message_dict = message_value->GetIfDict();
  ASSERT_TRUE(message_dict);
  const std::string* method = message_dict->FindString("method");
  ASSERT_EQ(*method, "Page.enable");
  int id = message_dict->FindInt("id").value_or(-1);
  ASSERT_EQ(id, 1);
}

TEST_F(SyncWebSocketImplTest, SendReceiveTimeout) {
  SyncWebSocketImpl sock(context_getter_.get());

  // The server might reply too quickly so that the response will be received
  // before we call ReceiveNextMessage; we must prevent it.
  base::WaitableEvent server_reply_allowed(
      base::WaitableEvent::ResetPolicy::AUTOMATIC,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  server_.SetMessageCallback(server_reply_allowed.GetWaitCallbackForTesting());

  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_TRUE(sock.Send("hi"));
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kTimeout,
            sock.ReceiveNextMessage(&message, Timeout(base::TimeDelta())));

  server_reply_allowed.Signal();
  // Receive the response to avoid possible deletion of the event while the
  // server thread has not yet returned from the call to Wait.
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
}

TEST_F(SyncWebSocketImplTest, SendReceiveLarge) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  std::string wrote_message(10 << 20, 'a');
  ASSERT_TRUE(sock.Send(wrote_message));
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_EQ(wrote_message.length(), message.length());
  ASSERT_EQ(wrote_message, message);
}

TEST_F(SyncWebSocketImplTest, SendReceiveMany) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_TRUE(sock.Send("1"));
  ASSERT_TRUE(sock.Send("2"));
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("1", message.c_str());
  ASSERT_TRUE(sock.Send("3"));
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("2", message.c_str());
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("3", message.c_str());
}

TEST_F(SyncWebSocketImplTest, CloseOnReceive) {
  server_.SetMessageAction(TestHttpServer::kCloseOnMessage);
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_TRUE(sock.Send("1"));
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("", message.c_str());
}

TEST_F(SyncWebSocketImplTest, CloseOnSend) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  server_.Stop();
  ASSERT_FALSE(sock.Send("1"));
}

TEST_F(SyncWebSocketImplTest, Reconnect) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_TRUE(sock.Send("1"));
  // Wait for SyncWebSocket to receive the response from the server.
  Timeout response_timeout(base::Seconds(20));
  while (!response_timeout.IsExpired()) {
    if (sock.IsConnected() && !sock.HasNextMessage())
      base::PlatformThread::Sleep(base::Milliseconds(10));
    else
      break;
  }
  server_.Stop();
  ASSERT_FALSE(sock.Send("2"));
  ASSERT_FALSE(sock.IsConnected());
  server_.Start();
  ASSERT_TRUE(sock.HasNextMessage());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_FALSE(sock.HasNextMessage());
  ASSERT_TRUE(sock.Send("3"));
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("3", message.c_str());
  ASSERT_FALSE(sock.HasNextMessage());
}

TEST_F(SyncWebSocketImplTest, NotificationArrives) {
  base::RunLoop run_loop;
  SyncWebSocketImpl sock(context_getter_.get());
  bool notified = false;

  sock.SetNotificationCallback(base::BindRepeating(
      [](bool& flag, base::RepeatingClosure callback) {
        flag = true;
        callback.Run();
      },
      std::ref(notified), run_loop.QuitClosure()));

  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  ASSERT_TRUE(sock.Send("there"));
  std::string message;

  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));

  // Notification must arrive via the message queue.
  // If it arrives earlier then we have a threading problem.
  EXPECT_FALSE(notified);

  run_loop.Run();

  EXPECT_TRUE(notified);
}

TEST_F(SyncWebSocketImplTest, PostMessage) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  sock.PostMessage("hi");
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  ASSERT_STREQ("hi", message.c_str());
}

// Before Connect() the socket drops a posted message. The callback of
// GetPostMessageCallback() from that time sends messages after Connect().
TEST_F(SyncWebSocketImplTest, PostMessageBeforeConnect) {
  SyncWebSocketImpl sock(context_getter_.get());
  sock.PostMessage("dropped1");
  SyncWebSocket::PostMessageCallback post_message =
      sock.GetPostMessageCallback();
  post_message.Run("dropped2");
  // Let the IO thread drop the two messages before the connection exists.
  client_thread_.FlushForTesting();

  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  post_message.Run("sent");
  // The server echoes only the message from the time after Connect().
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ("sent", message);
  EXPECT_FALSE(sock.HasNextMessage());
}

TEST_F(SyncWebSocketImplTest, PostMessageAfterRemoteDisconnect) {
  server_.SetMessageAction(TestHttpServer::kCloseOnMessage);
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  SyncWebSocket::PostMessageCallback post_message =
      sock.GetPostMessageCallback();
  // The server closes the connection when it receives this message.
  sock.PostMessage("1");
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            sock.ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(sock.IsConnected());

  // The IO thread drops the later messages.
  sock.PostMessage("late1");
  post_message.Run("late2");
  client_thread_.FlushForTesting();
  EXPECT_FALSE(sock.HasNextMessage());
}

// The session thread calls Send() while a different thread posts messages with
// the callback of GetPostMessageCallback(). Run this test under TSan and ASan
// too.
TEST_F(SyncWebSocketImplTest, ConcurrentSendAndPostMessage) {
  const int kMessageCount = 100;
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));

  base::Thread poster_thread("PosterThread");
  ASSERT_TRUE(poster_thread.Start());
  poster_thread.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](SyncWebSocket::PostMessageCallback post_message, int count) {
            for (int i = 0; i < count; ++i) {
              post_message.Run("post:" + base::NumberToString(i));
            }
          },
          sock.GetPostMessageCallback(), kMessageCount));
  for (int i = 0; i < kMessageCount; ++i) {
    ASSERT_TRUE(sock.Send("send:" + base::NumberToString(i)));
  }

  // The server echoes each message. Each writer keeps its own FIFO order.
  int next_sent = 0;
  int next_posted = 0;
  for (int i = 0; i < 2 * kMessageCount; ++i) {
    std::string message;
    ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
              sock.ReceiveNextMessage(&message, long_timeout()));
    if (base::StartsWith(message, "send:")) {
      EXPECT_EQ("send:" + base::NumberToString(next_sent++), message);
    } else {
      EXPECT_EQ("post:" + base::NumberToString(next_posted++), message);
    }
  }
  EXPECT_EQ(kMessageCount, next_sent);
  EXPECT_EQ(kMessageCount, next_posted);
}

TEST_F(SyncWebSocketImplTest, PostMessageCallbackAfterDestruction) {
  SyncWebSocket::PostMessageCallback post_message;
  {
    SyncWebSocketImpl sock(context_getter_.get());
    ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
    ASSERT_NO_FATAL_FAILURE(WaitForConnectTaskOnIOThread(sock));
    post_message = sock.GetPostMessageCallback();
  }
  // The write is a safe no-op: the IO thread checks the weak pointer.
  post_message.Run("late");
  client_thread_.FlushForTesting();
}

TEST_F(SyncWebSocketImplTest, RoutesCdpSessionToHandler) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  auto collector = base::MakeRefCounted<MessageCollector>();
  sock.RegisterCdpSessionHandler("CLIENT", collector->GetCallback());

  const std::string client_message =
      R"({"method":"Runtime.bindingCalled","sessionId":"CLIENT"})";
  const std::string page_message =
      R"({"method":"Page.loadEventFired","sessionId":"PAGE"})";
  // The server echoes the messages in the same order.
  ASSERT_TRUE(sock.Send(client_message));
  ASSERT_TRUE(sock.Send(page_message));

  // The session thread receives only the message of the other CDP session.
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ(page_message, message);
  EXPECT_FALSE(sock.HasNextMessage());

  std::vector<std::string> client_messages = collector->WaitForMessages(1);
  ASSERT_EQ(1u, client_messages.size());
  EXPECT_EQ(client_message, client_messages[0]);

  // After the removal of the handler the session thread receives the
  // messages of that CDP session again.
  sock.UnregisterCdpSessionHandler("CLIENT");
  ASSERT_TRUE(sock.Send(client_message));
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            sock.ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ(client_message, message);
}

// The IO thread deletes the core of the socket after the destructor returns.
// The destructor removes the handlers, so that the IO thread finds no handler
// for a later message and the bound state does not wait for the IO thread.
TEST_F(SyncWebSocketImplTest, DestructionReleasesCdpSessionHandlers) {
  bool destroyed = false;
  {
    SyncWebSocketImpl sock(context_getter_.get());
    sock.RegisterCdpSessionHandler(
        "CLIENT",
        base::BindRepeating(
            [](const base::ScopedClosureRunner&, std::string) {},
            base::ScopedClosureRunner(base::BindOnce(
                [](bool* destroyed) { *destroyed = true; }, &destroyed))));
    EXPECT_FALSE(destroyed);
  }
  // The destructor destroyed the callback on this thread.
  EXPECT_TRUE(destroyed);
}

// The session teardown starts on a different thread while the session thread
// waits in ReceiveNextMessage().
TEST_F(SyncWebSocketImplTest, AbortWakesReceiveNextMessage) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));

  base::Thread teardown_thread("TeardownThread");
  ASSERT_TRUE(teardown_thread.Start());
  teardown_thread.task_runner()->PostDelayedTask(
      FROM_HERE, sock.GetAbortCallback(), base::Milliseconds(100));

  // No message arrives. Without the abort this call waits for one minute.
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            sock.ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(sock.IsConnected());
  // The closed flag stays set.
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            sock.ReceiveNextMessage(&message, long_timeout()));
}

// After Abort(), HasNextMessage() and ReceiveNextMessage() agree: the queued
// messages are not available. A loop on HasNextMessage() then ends.
TEST_F(SyncWebSocketImplTest, AbortWithQueuedMessage) {
  SyncWebSocketImpl sock(context_getter_.get());
  ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
  // The server echoes the message.
  ASSERT_TRUE(sock.Send(R"({"method":"Page.loadEventFired"})"));
  Timeout timeout(base::Minutes(1));
  while (!sock.HasNextMessage()) {
    ASSERT_FALSE(timeout.IsExpired());
    base::PlatformThread::Sleep(base::Milliseconds(1));
  }

  sock.GetAbortCallback().Run();
  EXPECT_FALSE(sock.HasNextMessage());
  EXPECT_FALSE(sock.IsConnected());
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            sock.ReceiveNextMessage(&message, long_timeout()));
}

TEST_F(SyncWebSocketImplTest, AbortCallbackAfterDestruction) {
  base::RepeatingClosure abort;
  {
    SyncWebSocketImpl sock(context_getter_.get());
    ASSERT_TRUE(sock.Connect(server_.web_socket_url()));
    ASSERT_NO_FATAL_FAILURE(WaitForConnectTaskOnIOThread(sock));
    abort = sock.GetAbortCallback();
  }
  abort.Run();
}
