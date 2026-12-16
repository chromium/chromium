// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/pipe_connection.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/platform_file.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

namespace {

#if BUILDFLAG(IS_POSIX)
int ReadFromPipeNoBestEffort(base::PlatformFile file_in,
                             char* buffer,
                             int size) {
  return HANDLE_EINTR(read(file_in, buffer, size));
}
#elif BUILDFLAG(IS_WIN)
int ReadFromPipeNoBestEffort(base::PlatformFile file_in,
                             char* buffer,
                             int size) {
  unsigned long received = 0;
  if (!::ReadFile(file_in, buffer, size, &received, nullptr)) {
    return (GetLastError() == ERROR_BROKEN_PIPE) ? 0 : -1;
  }
  return static_cast<int>(received);
}
#endif

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
std::vector<uint8_t> ReadFromPipe(base::PlatformFile file_out, size_t size) {
  std::vector<uint8_t> buffer(size);
  size_t offset = 0;
  size_t rv = 0;
  for (; offset < size; offset += rv) {
    rv = ReadFromPipeNoBestEffort(file_out,
                                  reinterpret_cast<char*>(&buffer[offset]),
                                  base::saturated_cast<int>(size - offset));
    if (rv < 0) {
      buffer.resize(offset);
      break;
    }
  }
  return buffer;
}
#endif

#if BUILDFLAG(IS_POSIX)
int WriteToPipeNoBestEffort(base::PlatformFile file_out,
                            base::span<const char> buffer) {
  return HANDLE_EINTR(write(file_out, buffer.data(), buffer.size()));
}
#elif BUILDFLAG(IS_WIN)
int WriteToPipeNoBestEffort(base::PlatformFile file_out,
                            base::span<const char> buffer) {
  unsigned long written = 0;
  if (!::WriteFile(file_out, buffer.data(), buffer.size(), &written, nullptr)) {
    return -1;
  }
  return static_cast<int>(written);
}
#endif

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
int WriteToPipe(base::PlatformFile file_out, base::span<const char> buffer) {
  size_t offset = 0;
  int rv = 0;
  for (; offset < buffer.size(); offset += rv) {
    rv = WriteToPipeNoBestEffort(file_out, buffer.subspan(offset));
    if (rv < 0) {
      return rv;
    }
  }
  return static_cast<int>(offset);
}
#endif

class PipeConnectionTest : public testing::Test {
 protected:
  PipeConnectionTest() : long_timeout_(base::Minutes(1)) {}
  ~PipeConnectionTest() override = default;

  void SetUp() override {}

  void TearDown() override {}

  Timeout long_timeout() const { return Timeout(long_timeout_); }

#if BUILDFLAG(IS_WIN)
  bool CreatePipeConnection(std::unique_ptr<PipeConnection>* connection,
                            base::ScopedPlatformFile* read_pipe,
                            base::ScopedPlatformFile* write_pipe) {
    base::ScopedPlatformFile parent_to_child_read_file;
    base::ScopedPlatformFile parent_to_child_write_file;
    base::ScopedPlatformFile child_to_parent_read_file;
    base::ScopedPlatformFile child_to_parent_write_file;
    HANDLE parent_to_child_read_handle;
    HANDLE parent_to_child_write_handle;
    HANDLE child_to_parent_read_handle;
    HANDLE child_to_parent_write_handle;
    if (!CreatePipe(&parent_to_child_read_handle, &parent_to_child_write_handle,
                    nullptr, 0)) {
      return false;
    }
    parent_to_child_read_file.Set(parent_to_child_read_handle);
    parent_to_child_write_file.Set(parent_to_child_write_handle);
    if (!CreatePipe(&child_to_parent_read_handle, &child_to_parent_write_handle,
                    nullptr, 0)) {
      return false;
    }
    child_to_parent_read_file.Set(child_to_parent_read_handle);
    child_to_parent_write_file.Set(child_to_parent_write_handle);
    *connection =
        std::make_unique<PipeConnection>(std::move(child_to_parent_read_file),
                                         std::move(parent_to_child_write_file));
    *read_pipe = std::move(parent_to_child_read_file);
    *write_pipe = std::move(child_to_parent_write_file);
    return true;
  }
#elif BUILDFLAG(IS_POSIX)
  bool CreatePipeConnection(std::unique_ptr<PipeConnection>* connection,
                            base::ScopedPlatformFile* read_pipe,
                            base::ScopedPlatformFile* write_pipe) {
    base::ScopedPlatformFile parent_to_child_read_file;
    base::ScopedPlatformFile parent_to_child_write_file;
    base::ScopedPlatformFile child_to_parent_read_file;
    base::ScopedPlatformFile child_to_parent_write_file;
    if (!base::CreatePipe(&parent_to_child_read_file,
                          &parent_to_child_write_file)) {
      return false;
    }
    if (!base::CreatePipe(&child_to_parent_read_file,
                          &child_to_parent_write_file)) {
      return false;
    }
    if (!base::SetCloseOnExec(child_to_parent_read_file.get()) ||
        !base::SetCloseOnExec(parent_to_child_write_file.get())) {
      return false;
    }
    *connection =
        std::make_unique<PipeConnection>(std::move(child_to_parent_read_file),
                                         std::move(parent_to_child_write_file));
    *read_pipe = std::move(parent_to_child_read_file);
    *write_pipe = std::move(child_to_parent_write_file);
    return true;
  }
#endif

  bool Start(PipeConnection* connection) {
    return connection->Connect(GURL(""));
  }

  void SendResponse(base::PlatformFile pipe, const std::string& message) {
    // SAFETY: std::string is guaranteed to be null-terminated.
    UNSAFE_BUFFERS(base::span<const char> message_with_terminator(
        message.c_str(), message.size() + 1));
    WriteToPipe(pipe, message_with_terminator);
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  const base::TimeDelta long_timeout_;
};

}  // namespace

TEST_F(PipeConnectionTest, Ctor) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_FALSE(connection->IsConnected());
  EXPECT_FALSE(connection->HasNextMessage());
}

TEST_F(PipeConnectionTest, WriteToNotStarted) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_FALSE(connection->IsConnected());
  EXPECT_FALSE(connection->Send("drop it"));
}

TEST_F(PipeConnectionTest, ReadFromNotStarted) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  std::string message;
  EXPECT_FALSE(connection->IsConnected());
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ("", message);
}

TEST_F(PipeConnectionTest, Start) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
}

TEST_F(PipeConnectionTest, Send) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  const std::string expected_message = "Hello, World!";
  EXPECT_TRUE(connection->Send(expected_message));

  std::vector<uint8_t> actual_message_bytes =
      ReadFromPipe(read_pipe.get(), expected_message.size() + 1);
  EXPECT_EQ(expected_message.size() + 1, actual_message_bytes.size());
  std::string actual_message(
      reinterpret_cast<char*>(actual_message_bytes.data()),
      actual_message_bytes.size());
  EXPECT_EQ(static_cast<char>(0), actual_message.back());
  actual_message.resize(expected_message.size());
  EXPECT_EQ(expected_message, actual_message);
}

TEST_F(PipeConnectionTest, Receive) {
  base::RunLoop run_loop;
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));

  connection->SetNotificationCallback(run_loop.QuitClosure());
  task_environment_.GetMainThreadTaskRunner()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Seconds(10));

  const std::string expected_message = "Hello, World!";
  SendResponse(write_pipe.get(), expected_message);

  run_loop.Run();

  EXPECT_TRUE(connection->HasNextMessage());
  std::string actual_message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&actual_message, long_timeout()));
  EXPECT_EQ(expected_message, actual_message);
}

TEST_F(PipeConnectionTest, NotificationArrives) {
  base::RunLoop run_loop;
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  bool notified = false;

  connection->SetNotificationCallback(base::BindRepeating(
      [](bool* flag, base::RepeatingClosure callback) {
        *flag = true;
        callback.Run();
      },
      &notified, run_loop.QuitClosure()));

  EXPECT_TRUE(Start(connection.get()));

  SendResponse(write_pipe.get(), "ABC");

  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  task_environment_.GetMainThreadTaskRunner()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Seconds(10));

  // Notification must arrive via the message queue.
  // If it arrives earlier then we have a threading problem.
  EXPECT_FALSE(notified);

  run_loop.Run();

  EXPECT_TRUE(notified);
}

TEST_F(PipeConnectionTest, DetermineRecipient) {
  base::RunLoop run_loop;
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));

  std::string message_for_chromedriver = R"({
        "id": 1,
        "method": "Page.enable"
      })";
  std::string message_not_for_chromedriver = R"({
        "id": -1,
        "method": "Page.enable"
      })";
  SendResponse(write_pipe.get(), message_not_for_chromedriver);
  SendResponse(write_pipe.get(), message_for_chromedriver);
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));

  // Getting message id and method
  std::optional<base::Value> message_value =
      base::JSONReader::Read(message, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(message_value.has_value());
  base::DictValue* message_dict = message_value->GetIfDict();
  EXPECT_TRUE(message_dict);
  const std::string* method = message_dict->FindString("method");
  EXPECT_EQ(*method, "Page.enable");
  int id = message_dict->FindInt("id").value_or(-1);
  EXPECT_EQ(id, 1);
}

TEST_F(PipeConnectionTest, SendReceiveTimeout) {
  base::RunLoop run_loop;
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));

  std::string message;
  EXPECT_EQ(
      SyncWebSocket::StatusCode::kTimeout,
      connection->ReceiveNextMessage(&message, Timeout(base::TimeDelta())));
}

TEST_F(PipeConnectionTest, SendReceiveLarge) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  std::string wrote_message(10 << 20, 'a');
  SendResponse(write_pipe.get(), wrote_message);
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ(wrote_message.length(), message.length());
  EXPECT_EQ(wrote_message, message);
}

TEST_F(PipeConnectionTest, SendMany) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->Send("1"));
  EXPECT_TRUE(connection->Send("2"));
  std::vector<uint8_t> received_bytes = ReadFromPipe(read_pipe.get(), 4);
  EXPECT_EQ(4u, received_bytes.size());
  std::string received_string(reinterpret_cast<char*>(received_bytes.data()),
                              received_bytes.size());
  EXPECT_EQ('1', received_string[0]);
  EXPECT_EQ('\0', received_string[1]);
  EXPECT_EQ('2', received_string[2]);
  EXPECT_EQ('\0', received_string[3]);
}

TEST_F(PipeConnectionTest, ReceiveMany) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  SendResponse(write_pipe.get(), "1");
  SendResponse(write_pipe.get(), "2");
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ("1", message);
  SendResponse(write_pipe.get(), "3");
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ("2", message);
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ("3", message);
}

TEST_F(PipeConnectionTest, CloseBeforeReceive) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
  std::string message;
  write_pipe = base::ScopedPlatformFile();
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(connection->IsConnected());
  EXPECT_EQ("", message);
}

TEST_F(PipeConnectionTest, CloseOnReceive) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
  std::string message;
  const std::string message_part = "part of...";
  // No trailing \0, therefore the text must be discarded.
  WriteToPipe(write_pipe.get(), message_part);
  write_pipe = base::ScopedPlatformFile();
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(connection->IsConnected());
  EXPECT_EQ("", message);
}

TEST_F(PipeConnectionTest, CloseAfterResponse) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
  std::string message;
  SendResponse(write_pipe.get(), "Response");
  write_pipe = base::ScopedPlatformFile();
  EXPECT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ("Response", message);
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(connection->IsConnected());
}

TEST_F(PipeConnectionTest, CloseRemoteReadOnSend) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
  read_pipe = base::ScopedPlatformFile();
  // The return value is true because the actual IO is delayed.
  connection->Send("ignore");
  // By this moment the connection loss must be discovered by the IO thread.
  EXPECT_FALSE(connection->Send("2"));
  EXPECT_FALSE(connection->IsConnected());
}

TEST_F(PipeConnectionTest, CloseRemoteWriteOnSend) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
  write_pipe = base::ScopedPlatformFile();
  std::string message;
  // Wait until the IO thread discovers that the remote end is closed.
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  // This sending attempt invokes shutdown
  EXPECT_FALSE(connection->Send("1"));
  EXPECT_FALSE(connection->IsConnected());
  // Any following sending / reading attempts must fail gracefully
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(connection->Send("2"));
}

TEST_F(PipeConnectionTest, CloseRemoteWriteCausesShutdown) {
  base::RunLoop run_loop;
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  EXPECT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  EXPECT_TRUE(Start(connection.get()));
  EXPECT_TRUE(connection->IsConnected());
  write_pipe = base::ScopedPlatformFile();
  std::string message;
  // Wait until the IO thread discovers that the remote end is closed.
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));

  Timeout timeout{base::Seconds(10)};
  while (!connection->IsNull() && !timeout.IsExpired()) {
    run_loop.RunUntilIdle();
  }

  EXPECT_TRUE(connection->IsNull());
  EXPECT_FALSE(connection->IsConnected());
  EXPECT_FALSE(connection->Send("1"));
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
}

namespace {

// Collects the messages that the reader thread gives to a CDP session handler.
// The callback owns a reference to the collector. Thus, the collector stays
// valid while the reader thread can run the callback.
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

}  // namespace

TEST_F(PipeConnectionTest, PostMessage) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  const std::string expected_message = "Hello, World!";
  connection->PostMessage(expected_message);

  std::vector<uint8_t> actual_message_bytes =
      ReadFromPipe(read_pipe.get(), expected_message.size() + 1);
  ASSERT_EQ(expected_message.size() + 1, actual_message_bytes.size());
  std::string actual_message(
      reinterpret_cast<char*>(actual_message_bytes.data()),
      actual_message_bytes.size());
  EXPECT_EQ(static_cast<char>(0), actual_message.back());
  actual_message.resize(expected_message.size());
  EXPECT_EQ(expected_message, actual_message);
}

// The session thread calls Send() while a different thread posts messages with
// the callback of GetPostMessageCallback(). Run this test under TSan and ASan
// too.
TEST_F(PipeConnectionTest, ConcurrentSendAndPostMessage) {
  const int kMessageCount = 100;
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));

  size_t expected_size = 0;
  for (int i = 0; i < kMessageCount; ++i) {
    // Each message has the trailing zero character.
    expected_size += ("send:" + base::NumberToString(i)).size() + 1;
    expected_size += ("post:" + base::NumberToString(i)).size() + 1;
  }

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
          connection->GetPostMessageCallback(), kMessageCount));
  for (int i = 0; i < kMessageCount; ++i) {
    ASSERT_TRUE(connection->Send("send:" + base::NumberToString(i)));
  }

  std::vector<uint8_t> bytes = ReadFromPipe(read_pipe.get(), expected_size);
  ASSERT_EQ(expected_size, bytes.size());
  std::string received(reinterpret_cast<char*>(bytes.data()), bytes.size());
  // The last message has the trailing zero character too.
  ASSERT_EQ(static_cast<char>(0), received.back());
  received.pop_back();
  std::vector<std::string> messages =
      base::SplitString(received, std::string(1, '\0'), base::KEEP_WHITESPACE,
                        base::SPLIT_WANT_ALL);

  // The writer thread never interleaves the bytes of two messages, and each
  // writer keeps its own FIFO order.
  ASSERT_EQ(static_cast<size_t>(2 * kMessageCount), messages.size());
  int next_sent = 0;
  int next_posted = 0;
  for (const std::string& message : messages) {
    if (base::StartsWith(message, "send:")) {
      EXPECT_EQ("send:" + base::NumberToString(next_sent++), message);
    } else {
      EXPECT_EQ("post:" + base::NumberToString(next_posted++), message);
    }
  }
  EXPECT_EQ(kMessageCount, next_sent);
  EXPECT_EQ(kMessageCount, next_posted);
}

TEST_F(PipeConnectionTest, PostMessageCallbackAfterShutdown) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  SyncWebSocket::PostMessageCallback post_message =
      connection->GetPostMessageCallback();
  connection.reset();
  // The write is a safe no-op: the writer thread is gone.
  post_message.Run("late");
}

TEST_F(PipeConnectionTest, ShutdownDuringBlockedWrite) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  // The messages do not fit into the pipe buffer, and the test reads only one
  // byte. Thus the writer thread cannot complete the writes.
  const std::string large_message(1 << 20, 'x');
  for (int i = 0; i < 4; ++i) {
    connection->PostMessage(large_message);
  }
  // Wait until the writer thread is in the first write.
  std::vector<uint8_t> received = ReadFromPipe(read_pipe.get(), 1);
  ASSERT_EQ(1u, received.size());
  EXPECT_EQ('x', received[0]);
  // The destruction must cancel the write and return.
  connection.reset();
}

// The writer thread does not run before Connect(). PostMessage() and the
// callback of GetPostMessageCallback() drop the message.
TEST_F(PipeConnectionTest, PostMessageBeforeConnect) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  connection->PostMessage("dropped1");
  SyncWebSocket::PostMessageCallback post_message =
      connection->GetPostMessageCallback();
  post_message.Run("dropped2");

  ASSERT_TRUE(Start(connection.get()));
  // The callback from the time before Connect() drops the message, also after
  // Connect().
  post_message.Run("dropped3");

  // The pipe contains only the message that Send() wrote.
  const std::string message = "sent";
  ASSERT_TRUE(connection->Send(message));
  std::vector<uint8_t> received =
      ReadFromPipe(read_pipe.get(), message.size() + 1);
  ASSERT_EQ(message.size() + 1, received.size());
  EXPECT_EQ(message, std::string(received.begin(), received.end() - 1));
  EXPECT_EQ(0, received.back());
}

TEST_F(PipeConnectionTest, PostMessageAfterRemoteDisconnect) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  SyncWebSocket::PostMessageCallback post_message =
      connection->GetPostMessageCallback();
  // The remote end closes its reading end.
  read_pipe = base::ScopedPlatformFile();

  // The writer thread discovers the connection loss during this write.
  connection->PostMessage("ignore");
  // Send() runs on the writer thread after the posted write.
  EXPECT_FALSE(connection->Send("2"));
  EXPECT_FALSE(connection->IsConnected());

  // The writer thread drops the later messages.
  connection->PostMessage("late1");
  post_message.Run("late2");
  EXPECT_FALSE(connection->Send("3"));
}

// The destruction starts when the reader thread and the writer thread are at
// different points of their startup. It must return in each case.
TEST_F(PipeConnectionTest, RepeatedStartAndShutdown) {
  for (int i = 0; i < 20; ++i) {
    std::unique_ptr<PipeConnection> connection;
    base::ScopedPlatformFile read_pipe;
    base::ScopedPlatformFile write_pipe;
    ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
    ASSERT_TRUE(Start(connection.get()));
    if (i % 2 == 0) {
      // Wait until the writer thread runs. The reader thread starts at
      // approximately the same time.
      connection->PostMessage("x");
      std::vector<uint8_t> received = ReadFromPipe(read_pipe.get(), 2);
      ASSERT_EQ(2u, received.size());
    }
    connection.reset();
  }
}

TEST_F(PipeConnectionTest, RoutesCdpSessionToHandler) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  auto collector = base::MakeRefCounted<MessageCollector>();
  connection->RegisterCdpSessionHandler("CLIENT", collector->GetCallback());

  const std::string client_message =
      R"({"method":"Runtime.bindingCalled","sessionId":"CLIENT"})";
  const std::string page_message =
      R"({"method":"Page.loadEventFired","sessionId":"PAGE"})";
  SendResponse(write_pipe.get(), client_message);
  SendResponse(write_pipe.get(), page_message);

  // The session thread receives only the message of the other CDP session.
  std::string message;
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ(page_message, message);
  EXPECT_FALSE(connection->HasNextMessage());

  std::vector<std::string> client_messages = collector->WaitForMessages(1);
  ASSERT_EQ(1u, client_messages.size());
  EXPECT_EQ(client_message, client_messages[0]);

  // After the removal of the handler the session thread receives the
  // messages of that CDP session again.
  connection->UnregisterCdpSessionHandler("CLIENT");
  SendResponse(write_pipe.get(), client_message);
  ASSERT_EQ(SyncWebSocket::StatusCode::kOk,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_EQ(client_message, message);
}

// The session teardown starts on a different thread while the session thread
// waits in ReceiveNextMessage().
TEST_F(PipeConnectionTest, AbortWakesReceiveNextMessage) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));

  base::Thread teardown_thread("TeardownThread");
  ASSERT_TRUE(teardown_thread.Start());
  teardown_thread.task_runner()->PostDelayedTask(
      FROM_HERE, connection->GetAbortCallback(), base::Milliseconds(100));

  // No message arrives. Without the abort this call waits for one minute.
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
  EXPECT_FALSE(connection->IsConnected());
  // The closed flag stays set.
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
}

// After Abort(), HasNextMessage() and ReceiveNextMessage() agree: the queued
// messages are not available. A loop on HasNextMessage() then ends.
TEST_F(PipeConnectionTest, AbortWithQueuedMessage) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  SendResponse(write_pipe.get(), R"({"method":"Page.loadEventFired"})");
  Timeout timeout(base::Minutes(1));
  while (!connection->HasNextMessage()) {
    ASSERT_FALSE(timeout.IsExpired());
    base::PlatformThread::Sleep(base::Milliseconds(1));
  }

  connection->GetAbortCallback().Run();
  EXPECT_FALSE(connection->HasNextMessage());
  EXPECT_FALSE(connection->IsConnected());
  std::string message;
  EXPECT_EQ(SyncWebSocket::StatusCode::kDisconnected,
            connection->ReceiveNextMessage(&message, long_timeout()));
}

TEST_F(PipeConnectionTest, AbortCallbackAfterDestruction) {
  std::unique_ptr<PipeConnection> connection;
  base::ScopedPlatformFile read_pipe;
  base::ScopedPlatformFile write_pipe;
  ASSERT_TRUE(CreatePipeConnection(&connection, &read_pipe, &write_pipe));
  ASSERT_TRUE(Start(connection.get()));
  base::RepeatingClosure abort = connection->GetAbortCallback();
  connection.reset();
  abort.Run();
}
