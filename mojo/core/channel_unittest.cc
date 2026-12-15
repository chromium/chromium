// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/core/channel.h"

#include <atomic>
#include <optional>
#include <tuple>

#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/page_size.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/process/process_handle.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "build/build_config.h"
#include "mojo/core/embedder/features.h"
#include "mojo/core/ipcz_driver/envelope.h"
#include "mojo/core/platform_handle_utils.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/test/run_until.h"
#include "base/win/scoped_handle.h"
#endif

#if BUILDFLAG(IS_MAC)
#include <mach/mach.h>

#include "base/apple/scoped_mach_port.h"
#include "base/mac/process_requirement.h"
#endif

namespace mojo::core {

class TestChannel : public Channel {
 public:
  TestChannel(Channel::Delegate* delegate)
      : Channel(delegate, Channel::HandlePolicy::kAcceptHandles) {}

  char* GetReadBufferTest(size_t* buffer_capacity) {
    return GetReadBuffer(buffer_capacity);
  }

  bool OnReadCompleteTest(size_t bytes_read, size_t* next_read_size_hint) {
    return OnReadComplete(bytes_read, next_read_size_hint);
  }

  MOCK_METHOD(bool,
              GetReadPlatformHandles,
              (const void* payload,
               size_t payload_size,
               size_t num_handles,
               const void* extra_header,
               size_t extra_header_size,
               std::vector<PlatformHandle>* handles));
  MOCK_METHOD(bool,
              GetReadPlatformHandlesForIpcz,
              (size_t, std::vector<PlatformHandle>&));
  MOCK_METHOD(void, Start, ());
  MOCK_METHOD(void, ShutDownImpl, ());
  MOCK_METHOD(void, LeakHandle, ());

  void Write(MessagePtr message) override {}

 protected:
  ~TestChannel() override = default;
};

// Not using GMock as I don't think it supports movable types.
class MockChannelDelegate : public Channel::Delegate {
 public:
  explicit MockChannelDelegate(
      base::RepeatingClosure on_message = {},
      base::RepeatingCallback<void(Channel::Error)> on_error = {})
      : on_message_(std::move(on_message)), on_error_(std::move(on_error)) {}

  size_t GetReceivedPayloadSize() const { return payload_.size(); }

  const void* GetReceivedPayload() const { return payload_.data(); }

 protected:
  void OnChannelMessage(
      const void* payload,
      size_t payload_size,
      std::vector<PlatformHandle> handles,
      scoped_refptr<ipcz_driver::Envelope> envelope) override {
    auto payload_span = UNSAFE_TODO(
        base::span(static_cast<const char*>(payload), payload_size));
    payload_ = base::HeapArray<char>::CopiedFrom(payload_span);
    if (on_message_) {
      on_message_.Run();
    }
  }

  // Notify that an error has occured and the Channel will cease operation.
  void OnChannelError(Channel::Error error) override {
    if (on_error_) {
      on_error_.Run(error);
    }
  }

 private:
  base::HeapArray<char> payload_;
  base::RepeatingClosure on_message_;
  base::RepeatingCallback<void(Channel::Error)> on_error_;
};

Channel::MessagePtr CreateDefaultMessage(bool legacy_message) {
  const size_t payload_size = 100;
  Channel::MessagePtr message = Channel::Message::CreateMessage(
      payload_size, 0,
      legacy_message ? Channel::Message::MessageType::NORMAL_LEGACY
                     : Channel::Message::MessageType::NORMAL);
  char* payload = static_cast<char*>(message->mutable_payload());
  for (size_t i = 0; i < payload_size; i++) {
    UNSAFE_TODO(payload[i]) = static_cast<char>(i);
  }
  return message;
}

void TestMemoryEqual(const void* data1,
                     size_t data1_size,
                     const void* data2,
                     size_t data2_size) {
  ASSERT_EQ(data1_size, data2_size);
  const unsigned char* data1_char = static_cast<const unsigned char*>(data1);
  const unsigned char* data2_char = static_cast<const unsigned char*>(data2);
  for (size_t i = 0; i < data1_size; i++) {
    // ASSERT so we don't log tons of errors if the data is different.
    UNSAFE_TODO(ASSERT_EQ(data1_char[i], data2_char[i]));
  }
}

void TestMessagesAreEqual(Channel::Message* message1,
                          Channel::Message* message2,
                          bool legacy_messages) {
  // If any of the message is null, this is probably not what you wanted to
  // test.
  ASSERT_NE(nullptr, message1);
  ASSERT_NE(nullptr, message2);

  ASSERT_EQ(message1->payload_size(), message2->payload_size());
  EXPECT_EQ(message1->has_handles(), message2->has_handles());

  TestMemoryEqual(message1->payload(), message1->payload_size(),
                  message2->payload(), message2->payload_size());

  if (legacy_messages) {
    return;
  }

  ASSERT_EQ(message1->extra_header_size(), message2->extra_header_size());
  TestMemoryEqual(message1->extra_header(), message1->extra_header_size(),
                  message2->extra_header(), message2->extra_header_size());
}

TEST(ChannelTest, LegacyMessageDeserialization) {
  Channel::MessagePtr message = CreateDefaultMessage(true /* legacy_message */);
  Channel::MessagePtr deserialized_message =
      Channel::Message::Deserialize(message->data(), message->data_num_bytes(),
                                    Channel::HandlePolicy::kAcceptHandles);
  TestMessagesAreEqual(message.get(), deserialized_message.get(),
                       true /* legacy_message */);
}

TEST(ChannelTest, NonLegacyMessageDeserialization) {
  Channel::MessagePtr message =
      CreateDefaultMessage(false /* legacy_message */);
  Channel::MessagePtr deserialized_message =
      Channel::Message::Deserialize(message->data(), message->data_num_bytes(),
                                    Channel::HandlePolicy::kAcceptHandles);
  TestMessagesAreEqual(message.get(), deserialized_message.get(),
                       false /* legacy_message */);
}

TEST(ChannelTest, OnReadLegacyMessage) {
  size_t buffer_size = 100 * 1024;
  Channel::MessagePtr message = CreateDefaultMessage(true /* legacy_message */);

  MockChannelDelegate channel_delegate;
  scoped_refptr<TestChannel> channel = new TestChannel(&channel_delegate);
  char* read_buffer = channel->GetReadBufferTest(&buffer_size);
  ASSERT_LT(message->data_num_bytes(),
            buffer_size);  // Bad test. Increase buffer
                           // size.
  UNSAFE_TODO(memcpy(read_buffer, message->data(), message->data_num_bytes()));

  size_t next_read_size_hint = 0;
  EXPECT_TRUE(channel->OnReadCompleteTest(message->data_num_bytes(),
                                          &next_read_size_hint));

  TestMemoryEqual(message->payload(), message->payload_size(),
                  channel_delegate.GetReceivedPayload(),
                  channel_delegate.GetReceivedPayloadSize());
}

TEST(ChannelTest, OnReadNonLegacyMessage) {
  size_t buffer_size = 100 * 1024;
  Channel::MessagePtr message =
      CreateDefaultMessage(false /* legacy_message */);

  MockChannelDelegate channel_delegate;
  scoped_refptr<TestChannel> channel = new TestChannel(&channel_delegate);
  char* read_buffer = channel->GetReadBufferTest(&buffer_size);
  ASSERT_LT(message->data_num_bytes(),
            buffer_size);  // Bad test. Increase buffer
                           // size.
  UNSAFE_TODO(memcpy(read_buffer, message->data(), message->data_num_bytes()));

  size_t next_read_size_hint = 0;
  EXPECT_TRUE(channel->OnReadCompleteTest(message->data_num_bytes(),
                                          &next_read_size_hint));

  TestMemoryEqual(message->payload(), message->payload_size(),
                  channel_delegate.GetReceivedPayload(),
                  channel_delegate.GetReceivedPayloadSize());
}

class ChannelTestShutdownAndWriteDelegate : public Channel::Delegate {
 public:
  ChannelTestShutdownAndWriteDelegate(
      PlatformChannelEndpoint endpoint,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      scoped_refptr<Channel> client_channel,
      std::unique_ptr<base::Thread> client_thread,
      base::RepeatingClosure quit_closure)
      : quit_closure_(std::move(quit_closure)),
        client_channel_(std::move(client_channel)),
        client_thread_(std::move(client_thread)) {
    channel_ = Channel::Create(this, ConnectionParams(std::move(endpoint)),
                               Channel::HandlePolicy::kAcceptHandles,
                               std::move(task_runner));
    channel_->Start();
  }
  ~ChannelTestShutdownAndWriteDelegate() override { channel_->ShutDown(); }

  // Channel::Delegate implementation
  void OnChannelMessage(
      const void* payload,
      size_t payload_size,
      std::vector<PlatformHandle> handles,
      scoped_refptr<ipcz_driver::Envelope> envelope) override {
    ++message_count_;

    // If |client_channel_| exists then close it and its thread.
    if (client_channel_) {
      // Write a fresh message, making our channel readable again.
      Channel::MessagePtr message = CreateDefaultMessage(false);
      client_thread_->task_runner()->PostTask(
          FROM_HERE,
          base::BindOnce(&Channel::Write, client_channel_, std::move(message)));

      // Close the channel and wait for it to shutdown.
      client_channel_->ShutDown();
      client_channel_ = nullptr;

      client_thread_->Stop();
      client_thread_ = nullptr;
    }

    // Write a message to the channel, to verify whether this triggers an
    // OnChannelError callback before all messages were read.
    Channel::MessagePtr message = CreateDefaultMessage(false);
    channel_->Write(std::move(message));
  }

  void OnChannelError(Channel::Error error) override {
    EXPECT_EQ(2, message_count_);
    quit_closure_.Run();
  }

  base::RepeatingClosure quit_closure_;
  int message_count_ = 0;
  scoped_refptr<Channel> channel_;

  scoped_refptr<Channel> client_channel_;
  std::unique_ptr<base::Thread> client_thread_;
};

TEST(ChannelTest, PeerShutdownDuringRead) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel channel;

  // Create a "client" Channel with one end of the pipe, and Start() it.
  std::unique_ptr<base::Thread> client_thread =
      std::make_unique<base::Thread>("clientio_thread");
  client_thread->StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0));

  scoped_refptr<Channel> client_channel = Channel::Create(
      nullptr, ConnectionParams(channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kAcceptHandles, client_thread->task_runner());
  client_channel->Start();

  // On the "client" IO thread, create and write a message.
  Channel::MessagePtr message = CreateDefaultMessage(false);
  client_thread->task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&Channel::Write, client_channel, std::move(message)));

  // Create a "server" Channel with the other end of the pipe, and process the
  // messages from it. The |server_delegate| will ShutDown the client end of
  // the pipe after the first message, and quit the RunLoop when OnChannelError
  // is received.
  base::RunLoop run_loop;
  ChannelTestShutdownAndWriteDelegate server_delegate(
      channel.TakeLocalEndpoint(),
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      std::move(client_channel), std::move(client_thread),
      run_loop.QuitClosure());

  run_loop.Run();
}

class RejectHandlesDelegate : public Channel::Delegate {
 public:
  RejectHandlesDelegate() = default;

  RejectHandlesDelegate(const RejectHandlesDelegate&) = delete;
  RejectHandlesDelegate& operator=(const RejectHandlesDelegate&) = delete;

  size_t num_messages() const { return num_messages_; }

  // Channel::Delegate:
  void OnChannelMessage(
      const void* payload,
      size_t payload_size,
      std::vector<PlatformHandle> handles,
      scoped_refptr<ipcz_driver::Envelope> envelope) override {
    ++num_messages_;
  }

  void OnChannelError(Channel::Error error) override { quit_on_error_.Run(); }

  void WaitForError() { wait_for_error_loop_.Run(); }

 private:
  size_t num_messages_ = 0;
  base::RunLoop wait_for_error_loop_;
  base::RepeatingClosure quit_on_error_ = wait_for_error_loop_.QuitClosure();
};

TEST(ChannelTest, RejectHandles) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  RejectHandlesDelegate receiver_delegate;
  scoped_refptr<Channel> receiver =
      Channel::Create(&receiver_delegate,
                      ConnectionParams(platform_channel.TakeLocalEndpoint()),
                      Channel::HandlePolicy::kRejectHandles,
                      base::SingleThreadTaskRunner::GetCurrentDefault());
  receiver->Start();

  RejectHandlesDelegate sender_delegate;
  scoped_refptr<Channel> sender = Channel::Create(
      &sender_delegate, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kRejectHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  sender->Start();

  // Create another platform channel just to stuff one of its endpoint handles
  // into a message. Sending this message to the receiver should cause the
  // receiver to reject it and close the Channel without ever dispatching the
  // message.
  PlatformChannel dummy_channel;
  std::vector<mojo::PlatformHandle> handles;
  handles.push_back(dummy_channel.TakeLocalEndpoint().TakePlatformHandle());
  auto message = Channel::Message::CreateMessage(0 /* payload_size */,
                                                 1 /* max_handles */);
  message->SetHandles(std::move(handles));
  sender->Write(std::move(message));

  receiver_delegate.WaitForError();
  EXPECT_EQ(0u, receiver_delegate.num_messages());
}

TEST(ChannelTest, DeserializeMessage_BadExtraHeaderSize) {
  // Verifies that a message payload is rejected when the extra header chunk
  // size not properly aligned.
  constexpr uint16_t kBadAlignment = kChannelMessageAlignment + 1;
  constexpr uint16_t kTotalHeaderSize =
      sizeof(Channel::Message::Header) + kBadAlignment;
  constexpr uint32_t kEmptyPayloadSize = 8;
  constexpr uint32_t kMessageSize = kTotalHeaderSize + kEmptyPayloadSize;
  char message[kMessageSize];
  UNSAFE_TODO(memset(message, 0, kMessageSize));

  Channel::Message::Header* header =
      reinterpret_cast<Channel::Message::Header*>(&message[0]);
  header->num_bytes = kMessageSize;
  header->num_header_bytes = kTotalHeaderSize;
  header->message_type = Channel::Message::MessageType::NORMAL;
  header->num_handles = 0;
  EXPECT_EQ(nullptr,
            Channel::Message::Deserialize(&message[0], kMessageSize,
                                          Channel::HandlePolicy::kAcceptHandles,
                                          base::kNullProcessHandle));
}

// This test is only enabled for Linux-based platforms.
#if !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_FUCHSIA)
TEST(ChannelTest, DeserializeMessage_NonZeroExtraHeaderSize) {
  // Verifies that a message payload is rejected when the extra header chunk
  // size anything but zero on Linux, even if it's aligned.
  constexpr uint16_t kTotalHeaderSize =
      sizeof(Channel::Message::Header) + kChannelMessageAlignment;
  constexpr uint32_t kEmptyPayloadSize = 8;
  constexpr uint32_t kMessageSize = kTotalHeaderSize + kEmptyPayloadSize;
  char message[kMessageSize];
  UNSAFE_TODO(memset(message, 0, kMessageSize));

  Channel::Message::Header* header =
      reinterpret_cast<Channel::Message::Header*>(&message[0]);
  header->num_bytes = kMessageSize;
  header->num_header_bytes = kTotalHeaderSize;
  header->message_type = Channel::Message::MessageType::NORMAL;
  header->num_handles = 0;
  EXPECT_EQ(nullptr,
            Channel::Message::Deserialize(&message[0], kMessageSize,
                                          Channel::HandlePolicy::kAcceptHandles,
                                          base::kNullProcessHandle));
}
#endif

class CountingChannelDelegate : public Channel::Delegate {
 public:
  explicit CountingChannelDelegate(
      base::OnceClosure on_final_message,
      base::RepeatingClosure on_error = base::DoNothing())
      : on_final_message_(std::move(on_final_message)),
        on_error_(std::move(on_error)) {}
  ~CountingChannelDelegate() override = default;

  void OnChannelMessage(
      const void* payload,
      size_t payload_size,
      std::vector<PlatformHandle> handles,
      scoped_refptr<ipcz_driver::Envelope> envelope) override {
    // If this is the special "final message", run the closure.
    if (payload_size == 1) {
      auto* payload_str = reinterpret_cast<const char*>(payload);
      if (payload_str[0] == '!') {
        std::move(on_final_message_).Run();
        return;
      }
    }

    ++message_count_;
  }

  void OnChannelError(Channel::Error error) override {
    ++error_count_;
    on_error_.Run();
  }

  size_t message_count_ = 0;
  size_t error_count_ = 0;

 private:
  base::OnceClosure on_final_message_;
  base::RepeatingClosure on_error_;
};

TEST(ChannelTest, PeerStressTest) {
  constexpr size_t kLotsOfMessages = 1024;

  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  base::RunLoop run_loop;

  // Both channels should receive all the messages that each is sent. When
  // the count becomes 2 (indicating both channels have received the final
  // message), quit the main test thread's run loop.
  std::atomic_int count_channels_received_final_message(0);
  auto quit_when_both_channels_received_final_message = base::BindRepeating(
      [](std::atomic_int* count_channels_received_final_message,
         base::OnceClosure quit_closure) {
        if (++(*count_channels_received_final_message) == 2) {
          std::move(quit_closure).Run();
        }
      },
      base::Unretained(&count_channels_received_final_message),
      run_loop.QuitClosure());

  // Create a second IO thread for the peer channel.
  base::Thread::Options thread_options;
  thread_options.message_pump_type = base::MessagePumpType::IO;
  base::Thread peer_thread("peer_b_io");
  peer_thread.StartWithOptions(std::move(thread_options));

  // Create two channels that run on separate threads.
  PlatformChannel platform_channel;

  CountingChannelDelegate delegate_a(
      quit_when_both_channels_received_final_message);
  scoped_refptr<Channel> channel_a = Channel::Create(
      &delegate_a, ConnectionParams(platform_channel.TakeLocalEndpoint()),
      Channel::HandlePolicy::kRejectHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());

  CountingChannelDelegate delegate_b(
      quit_when_both_channels_received_final_message);
  scoped_refptr<Channel> channel_b = Channel::Create(
      &delegate_b, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kRejectHandles, peer_thread.task_runner());

  // Send a lot of messages, followed by a final terminating message.
  auto send_lots_of_messages = [](scoped_refptr<Channel> channel) {
    for (size_t i = 0; i < kLotsOfMessages; ++i) {
      channel->Write(Channel::Message::CreateMessage(0, 0));
    }
  };
  auto send_final_message = [](scoped_refptr<Channel> channel) {
    auto message = Channel::Message::CreateMessage(1, 0);
    auto* payload = static_cast<char*>(message->mutable_payload());
    payload[0] = '!';
    channel->Write(std::move(message));
  };

  channel_a->Start();
  channel_b->Start();

  send_lots_of_messages(channel_a);
  send_lots_of_messages(channel_b);

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(send_lots_of_messages, channel_a));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(send_lots_of_messages, channel_a));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(send_final_message, channel_a));

  peer_thread.task_runner()->PostTask(
      FROM_HERE, base::BindOnce(send_lots_of_messages, channel_b));
  peer_thread.task_runner()->PostTask(
      FROM_HERE, base::BindOnce(send_lots_of_messages, channel_b));
  peer_thread.task_runner()->PostTask(
      FROM_HERE, base::BindOnce(send_final_message, channel_b));

  // Run until quit_when_both_channels_received_final_message quits the loop.
  run_loop.Run();

  channel_a->ShutDown();
  channel_b->ShutDown();

  peer_thread.StopSoon();

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(kLotsOfMessages * 3, delegate_a.message_count_);
  EXPECT_EQ(kLotsOfMessages * 3, delegate_b.message_count_);

  // `channel_a` shuts down first, so its delegate definitely shouldn't observe
  // an error. Note that `delegate_b` can correctly observe an error in this
  // test for some Channel implementations, so we don't enforce expectations.
  EXPECT_EQ(0u, delegate_a.error_count_);
}

class CallbackChannelDelegate : public Channel::Delegate {
 public:
  CallbackChannelDelegate() = default;

  CallbackChannelDelegate(const CallbackChannelDelegate&) = delete;
  CallbackChannelDelegate& operator=(const CallbackChannelDelegate&) = delete;

  void OnChannelMessage(
      const void* payload,
      size_t payload_size,
      std::vector<PlatformHandle> handles,
      scoped_refptr<ipcz_driver::Envelope> envelope) override {
    if (on_message_) {
      std::move(on_message_).Run();
    }
  }

  void OnChannelError(Channel::Error error) override {
    if (on_error_) {
      std::move(on_error_).Run();
    }
  }

  void set_on_message(base::OnceClosure on_message) {
    on_message_ = std::move(on_message);
  }

  void set_on_error(base::OnceClosure on_error) {
    on_error_ = std::move(on_error);
  }

 private:
  base::OnceClosure on_message_;
  base::OnceClosure on_error_;
};

TEST(ChannelTest, MessageSizeTest) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  CallbackChannelDelegate receiver_delegate;
  scoped_refptr<Channel> receiver =
      Channel::Create(&receiver_delegate,
                      ConnectionParams(platform_channel.TakeLocalEndpoint()),
                      Channel::HandlePolicy::kAcceptHandles,
                      base::SingleThreadTaskRunner::GetCurrentDefault());
  receiver->Start();

  MockChannelDelegate sender_delegate;
  scoped_refptr<Channel> sender = Channel::Create(
      &sender_delegate, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  sender->Start();

  for (uint32_t i = 0; i < base::GetPageSize() * 4; ++i) {
    SCOPED_TRACE(base::StringPrintf("message size %d", i));

    bool got_message = false, got_error = false;
    base::RunLoop loop;
    auto quit = loop.QuitClosure();
    receiver_delegate.set_on_message(
        base::BindLambdaForTesting([&got_message, &quit]() {
          got_message = true;
          quit.Run();
        }));
    receiver_delegate.set_on_error(
        base::BindLambdaForTesting([&got_error, &quit]() {
          got_error = true;
          quit.Run();
        }));

    auto message = Channel::Message::CreateMessage(i, 0);
    UNSAFE_TODO(memset(message->mutable_payload(), 0xAB, i));
    sender->Write(std::move(message));

    loop.Run();

    EXPECT_TRUE(got_message);
    EXPECT_FALSE(got_error);
  }
}

#if BUILDFLAG(IS_WIN)
namespace {

// Starts an overlapped read through `handle` with `overlapped`, and cancels it.
// I/O completion port association belongs to a pipe end's file object rather
// than to any one handle, so if `handle` shares its pipe end with a Channel,
// the read's completion is queued on that Channel's completion key.
void StartAndCancelRead(HANDLE handle, OVERLAPPED& overlapped) {
  base::win::ScopedHandle event(::CreateEvent(nullptr, TRUE, FALSE, nullptr));
  ASSERT_TRUE(event.is_valid());
  overlapped.hEvent = event.get();
  char buffer = 0;
  ASSERT_FALSE(
      ::ReadFile(handle, &buffer, sizeof(buffer), nullptr, &overlapped));
  ASSERT_EQ(static_cast<DWORD>(ERROR_IO_PENDING), ::GetLastError());
  ASSERT_TRUE(::CancelIoEx(handle, &overlapped));
  DWORD bytes_read = 0;
  EXPECT_FALSE(::GetOverlappedResult(handle, &overlapped, &bytes_read,
                                     /*bWait=*/TRUE));
  EXPECT_EQ(static_cast<DWORD>(ERROR_OPERATION_ABORTED), ::GetLastError());
}

}  // namespace

// Tests that ChannelWin ignores completions of I/O it did not start, such as a
// read issued and cancelled through another handle to its pipe end.
TEST(ChannelWinTest, IgnoresIOCompletionsItDidNotStart) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;
  PlatformChannelEndpoint receiver_endpoint =
      platform_channel.TakeLocalEndpoint();
  PlatformChannelEndpoint other_endpoint = receiver_endpoint.Clone();
  ASSERT_TRUE(other_endpoint.is_valid());

  CallbackChannelDelegate receiver_delegate;
  scoped_refptr<Channel> receiver = Channel::Create(
      &receiver_delegate, ConnectionParams(std::move(receiver_endpoint)),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  receiver->Start();

  MockChannelDelegate sender_delegate;
  scoped_refptr<Channel> sender = Channel::Create(
      &sender_delegate, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  sender->Start();

  // Let the receiver register its handle and start reading.
  base::RunLoop start_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, start_loop.QuitClosure());
  start_loop.Run();

  OVERLAPPED overlapped = {};
  ASSERT_NO_FATAL_FAILURE(StartAndCancelRead(
      other_endpoint.platform_handle().GetHandle().get(), overlapped));

  // The receiver must neither fail nor stop reading.
  bool got_error = false;
  base::RunLoop loop;
  receiver_delegate.set_on_message(loop.QuitClosure());
  receiver_delegate.set_on_error(base::BindLambdaForTesting([&] {
    got_error = true;
    loop.Quit();
  }));
  sender->Write(Channel::Message::CreateMessage(0, 0));
  loop.Run();
  EXPECT_FALSE(got_error);

  // Once shut down, only our references to the Channels remain.
  receiver->ShutDown();
  sender->ShutDown();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return receiver->HasOneRef() && sender->HasOneRef(); }));
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
TEST(ChannelTest, SendToDeadMachPortName) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  // Create a second IO thread for the B channel. It needs to process tasks
  // separately from channel A.
  base::Thread::Options thread_options;
  thread_options.message_pump_type = base::MessagePumpType::IO;
  base::Thread peer_thread("channel_b_io");
  peer_thread.StartWithOptions(std::move(thread_options));

  // Create a PlatformChannel send/receive right pair.
  PlatformChannel platform_channel;

  mach_port_urefs_t send = 0, dead = 0;
  mach_port_t send_name = platform_channel.local_endpoint()
                              .platform_handle()
                              .GetMachSendRight()
                              .get();

  auto get_send_name_refs = [&send, &dead, send_name]() {
    kern_return_t kr = mach_port_get_refs(mach_task_self(), send_name,
                                          MACH_PORT_RIGHT_SEND, &send);
    ASSERT_EQ(kr, KERN_SUCCESS);
    kr = mach_port_get_refs(mach_task_self(), send_name,
                            MACH_PORT_RIGHT_DEAD_NAME, &dead);
    ASSERT_EQ(kr, KERN_SUCCESS);
  };

  get_send_name_refs();
  EXPECT_EQ(1u, send);
  EXPECT_EQ(0u, dead);

  // Add an extra send right.
  ASSERT_EQ(KERN_SUCCESS, mach_port_mod_refs(mach_task_self(), send_name,
                                             MACH_PORT_RIGHT_SEND, 1));
  get_send_name_refs();
  EXPECT_EQ(2u, send);
  EXPECT_EQ(0u, dead);
  base::apple::ScopedMachSendRight extra_send(send_name);

  // Channel A gets created with the Mach send right from |platform_channel|.
  CallbackChannelDelegate delegate_a;
  scoped_refptr<Channel> channel_a = Channel::Create(
      &delegate_a, ConnectionParams(platform_channel.TakeLocalEndpoint()),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  channel_a->Start();

  // Channel B gets the receive right.
  MockChannelDelegate delegate_b;
  scoped_refptr<Channel> channel_b = Channel::Create(
      &delegate_b, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kAcceptHandles, peer_thread.task_runner());
  channel_b->Start();

  // Ensure the channels have started and are talking.
  channel_b->Write(Channel::Message::CreateMessage(0, 0));

  {
    base::RunLoop loop;
    delegate_a.set_on_message(loop.QuitClosure());
    loop.Run();
  }

  // Queue two messages from B to A. Two are required so that channel A does
  // not immediately process the dead-name notification when channel B shuts
  // down.
  channel_b->Write(Channel::Message::CreateMessage(0, 0));
  channel_b->Write(Channel::Message::CreateMessage(0, 0));

  // Turn Channel A's send right into a dead name.
  channel_b->ShutDown();
  channel_b = nullptr;

  // ShutDown() posts a task on the channel's TaskRunner, so wait for that
  // to run.
  base::WaitableEvent event;
  peer_thread.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&base::WaitableEvent::Signal, base::Unretained(&event)));
  event.Wait();

  // Force a send-to-dead-name on Channel A.
  channel_a->Write(Channel::Message::CreateMessage(0, 0));

  {
    base::RunLoop loop;
    delegate_a.set_on_error(base::BindOnce(
        [](scoped_refptr<Channel> channel, base::RunLoop* loop) {
          channel->ShutDown();
          channel = nullptr;
          loop->QuitWhenIdle();
        },
        channel_a, base::Unretained(&loop)));
    loop.Run();
  }

  // The only remaining ref should be the extra one that was added in the test.
  get_send_name_refs();
  EXPECT_EQ(0u, send);
  EXPECT_EQ(1u, dead);
}

// A receive-mode ChannelMac must ignore kernel MACH_NOTIFY_DEAD_NAME messages
// delivered to an externally supplied receive port (which a prior holder of
// that receive right could have registered for a port name in another task's
// IPC space) without releasing `not_port` or disconnecting.
TEST(ChannelTest, IgnoresExternalDeadNameNotificationOnReceivePort) {
  CallbackChannelDelegate client_delegate;
  CallbackChannelDelegate server_delegate;
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  PlatformChannel platform_channel;
  mach_port_t receive_port = platform_channel.remote_endpoint()
                                 .platform_handle()
                                 .GetMachReceiveRight()
                                 .get();

  auto get_dead_name_refs = [](mach_port_t name) {
    mach_port_urefs_t refs = 0;
    EXPECT_EQ(KERN_SUCCESS,
              mach_port_get_refs(mach_task_self(), name,
                                 MACH_PORT_RIGHT_DEAD_NAME, &refs));
    return refs;
  };

  auto request_dead_name = [receive_port](mach_port_t watched) {
    base::apple::ScopedMachSendRight previous;
    ASSERT_EQ(KERN_SUCCESS,
              mach_port_request_notification(
                  mach_task_self(), watched, MACH_NOTIFY_DEAD_NAME, 0,
                  receive_port, MACH_MSG_TYPE_MAKE_SEND_ONCE,
                  base::apple::ScopedMachSendRight::Receiver(previous).get()));
  };

  // Register two unrelated dead-name notifications targeting `receive_port`
  // before the channel takes ownership of it: one fired before handshake and
  // one fired after handshake.
  base::apple::ScopedMachReceiveRight pre_receive;
  base::apple::ScopedMachSendRight pre_send;
  ASSERT_TRUE(base::apple::CreateMachPort(&pre_receive, &pre_send));
  ASSERT_NO_FATAL_FAILURE(request_dead_name(pre_send.get()));

  base::apple::ScopedMachReceiveRight post_receive;
  base::apple::ScopedMachSendRight post_send;
  ASSERT_TRUE(base::apple::CreateMachPort(&post_receive, &post_send));
  ASSERT_NO_FATAL_FAILURE(request_dead_name(post_send.get()));

  // Queue the first kernel MACH_NOTIFY_DEAD_NAME ahead of the handshake.
  pre_receive.reset();
  // One dead-name ref from `pre_send` plus one from the fired notification.
  ASSERT_EQ(2u, get_dead_name_refs(pre_send.get()));

  scoped_refptr<Channel> server = Channel::Create(
      &server_delegate, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  server->Start();

  scoped_refptr<Channel> client = Channel::Create(
      &client_delegate, ConnectionParams(platform_channel.TakeLocalEndpoint()),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  client->Start();

  auto send_and_wait = [&]() {
    bool got_message = false;
    bool got_error = false;
    base::RunLoop loop;
    auto quit = loop.QuitClosure();
    server_delegate.set_on_message(base::BindLambdaForTesting([&]() {
      got_message = true;
      quit.Run();
    }));
    server_delegate.set_on_error(base::BindLambdaForTesting([&]() {
      got_error = true;
      quit.Run();
    }));
    client->Write(Channel::Message::CreateMessage(0, 0));
    loop.Run();
    server_delegate.set_on_message({});
    server_delegate.set_on_error({});
    EXPECT_FALSE(got_error);
    return got_message && !got_error;
  };

  bool pre_ok = send_and_wait();
  mach_port_urefs_t pre_refs = get_dead_name_refs(pre_send.get());
  EXPECT_EQ(2u, pre_refs);
  if (pre_refs == 2u) {
    EXPECT_EQ(KERN_SUCCESS, mach_port_mod_refs(mach_task_self(), pre_send.get(),
                                               MACH_PORT_RIGHT_DEAD_NAME, -1));
  }
  ASSERT_TRUE(pre_ok);

  // Fire the second kernel MACH_NOTIFY_DEAD_NAME after handshake completion.
  post_receive.reset();
  ASSERT_EQ(2u, get_dead_name_refs(post_send.get()));

  bool post_ok = send_and_wait();
  mach_port_urefs_t post_refs = get_dead_name_refs(post_send.get());
  EXPECT_EQ(2u, post_refs);
  if (post_refs == 2u) {
    EXPECT_EQ(KERN_SUCCESS,
              mach_port_mod_refs(mach_task_self(), post_send.get(),
                                 MACH_PORT_RIGHT_DEAD_NAME, -1));
  }
  ASSERT_TRUE(post_ok);

  // Genuine peer death must still disconnect the receive-mode channel.
  {
    base::RunLoop loop;
    server_delegate.set_on_error(loop.QuitClosure());
    client->ShutDown();
    client = nullptr;
    loop.Run();
  }

  server->ShutDown();
  server = nullptr;
  base::RunLoop shutdown_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, shutdown_loop.QuitClosure());
  shutdown_loop.Run();
}

// Messages queued by the peer before it shuts down must be delivered to a
// receive-mode ChannelMac before the disconnect error from its dead-name
// notification.
TEST(ChannelTest, ReceiveModeDrainsQueuedMessagesBeforeDeadName) {
  constexpr size_t kNumMessages = 5;
  size_t message_count = 0;
  std::optional<Channel::Error> received_error;
  base::OnceClosure on_first_message;
  base::OnceClosure on_error;

  MockChannelDelegate server_delegate(
      base::BindLambdaForTesting([&]() {
        EXPECT_FALSE(received_error.has_value());
        ++message_count;
        if (on_first_message) {
          std::move(on_first_message).Run();
        }
      }),
      base::BindLambdaForTesting([&](Channel::Error error) {
        received_error = error;
        if (on_error) {
          std::move(on_error).Run();
        }
      }));
  MockChannelDelegate client_delegate;

  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  base::Thread::Options thread_options;
  thread_options.message_pump_type = base::MessagePumpType::IO;
  base::Thread peer_thread("channel_client_io");
  peer_thread.StartWithOptions(std::move(thread_options));

  PlatformChannel platform_channel;
  scoped_refptr<Channel> server = Channel::Create(
      &server_delegate, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  server->Start();

  scoped_refptr<Channel> client = Channel::Create(
      &client_delegate, ConnectionParams(platform_channel.TakeLocalEndpoint()),
      Channel::HandlePolicy::kAcceptHandles, peer_thread.task_runner());
  client->Start();

  {
    base::RunLoop loop;
    on_first_message = loop.QuitClosure();
    client->Write(Channel::Message::CreateMessage(0, 0));
    loop.Run();
  }
  ASSERT_EQ(1u, message_count);
  ASSERT_FALSE(received_error.has_value());
  message_count = 0;

  // Queue messages and shut down the client while the server's IO thread is
  // paused so both the messages and the dead-name notification are ready at the
  // same time.
  for (size_t i = 0; i < kNumMessages; ++i) {
    client->Write(Channel::Message::CreateMessage(0, 0));
  }
  client->ShutDown();
  client = nullptr;
  base::WaitableEvent event;
  peer_thread.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&base::WaitableEvent::Signal, base::Unretained(&event)));
  event.Wait();

  {
    base::RunLoop loop;
    on_error = loop.QuitClosure();
    loop.Run();
  }
  EXPECT_EQ(Channel::Error::kDisconnected, received_error);
  EXPECT_EQ(kNumMessages, message_count);

  server->ShutDown();
  server = nullptr;
  base::RunLoop shutdown_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, shutdown_loop.QuitClosure());
  shutdown_loop.Run();
}

// ReceiveHandshake() must reject malformed handshake messages: oversized
// messages with an inline body (which could forge the audit trailer), complex
// messages carrying descriptors (without leaking them), handshakes with a
// send-once reply port, and handshakes with a null or dead reply port.
TEST(ChannelTest, RejectsMalformedHandshakes) {
  constexpr mach_msg_id_t kChannelMacHandshakeMsgId = 'mjhs';

  auto get_send_refs = [](mach_port_t name) {
    mach_port_urefs_t refs = 0;
    EXPECT_EQ(KERN_SUCCESS, mach_port_get_refs(mach_task_self(), name,
                                               MACH_PORT_RIGHT_SEND, &refs));
    return refs;
  };

  auto get_msg_count = [](mach_port_t port) {
    mach_port_status_t status = {};
    mach_msg_type_number_t count = MACH_PORT_RECEIVE_STATUS_COUNT;
    EXPECT_EQ(KERN_SUCCESS,
              mach_port_get_attributes(
                  mach_task_self(), port, MACH_PORT_RECEIVE_STATUS,
                  reinterpret_cast<mach_port_info_t>(&status), &count));
    return status.mps_msgcount;
  };

  auto send_and_expect_rejected = [](auto&& send_handshake) {
    std::optional<Channel::Error> received_error;
    base::OnceClosure on_error;
    MockChannelDelegate server_delegate(
        {}, base::BindLambdaForTesting([&](Channel::Error error) {
          if (!received_error.has_value()) {
            received_error = error;
          }
          if (on_error) {
            std::move(on_error).Run();
          }
        }));
    base::test::SingleThreadTaskEnvironment task_environment(
        base::test::TaskEnvironment::MainThreadType::IO);

    PlatformChannel platform_channel;
    base::apple::ScopedMachSendRight client_send =
        platform_channel.TakeLocalEndpoint()
            .TakePlatformHandle()
            .TakeMachSendRight();
    scoped_refptr<Channel> server =
        Channel::Create(&server_delegate,
                        ConnectionParams(platform_channel.TakeRemoteEndpoint()),
                        Channel::HandlePolicy::kAcceptHandles,
                        base::SingleThreadTaskRunner::GetCurrentDefault());
    server->Start();

    // Queue an outbound message to verify a rejected handshake never flushes
    // pending messages to the sender's reply port.
    server->Write(Channel::Message::CreateMessage(0, 0));

    kern_return_t kr = send_handshake(client_send.get());
    EXPECT_EQ(KERN_SUCCESS, kr);
    if (kr == KERN_SUCCESS) {
      base::RunLoop loop;
      on_error = loop.QuitClosure();
      loop.Run();
      EXPECT_EQ(Channel::Error::kConnectionFailed, received_error);
    }

    server->ShutDown();
    server = nullptr;
    base::RunLoop shutdown_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, shutdown_loop.QuitClosure());
    shutdown_loop.Run();
  };

  // Handshake carrying an inline body (e.g., a forged audit trailer).
  {
    base::apple::ScopedMachReceiveRight reply_receive;
    base::apple::ScopedMachSendRight reply_send;
    ASSERT_TRUE(base::apple::CreateMachPort(&reply_receive, &reply_send));
    send_and_expect_rejected([&](mach_port_t dest) {
      struct {
        mach_msg_header_t header;
        mach_msg_audit_trailer_t fake_trailer;
      } msg{};
      msg.header.msgh_bits =
          MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_COPY_SEND);
      msg.header.msgh_size = sizeof(msg);
      msg.header.msgh_remote_port = dest;
      msg.header.msgh_local_port = reply_send.get();
      msg.header.msgh_id = kChannelMacHandshakeMsgId;
      return mach_msg(&msg.header, MACH_SEND_MSG, sizeof(msg), 0,
                      MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    });
    EXPECT_EQ(0u, get_msg_count(reply_receive.get()));
    EXPECT_EQ(1u, get_send_refs(reply_send.get()));
  }

  // Complex handshake carrying a port descriptor.
  {
    base::apple::ScopedMachReceiveRight reply_receive;
    base::apple::ScopedMachSendRight reply_send;
    ASSERT_TRUE(base::apple::CreateMachPort(&reply_receive, &reply_send));
    base::apple::ScopedMachReceiveRight extra_receive;
    base::apple::ScopedMachSendRight extra_send;
    ASSERT_TRUE(base::apple::CreateMachPort(&extra_receive, &extra_send));
    send_and_expect_rejected([&](mach_port_t dest) {
      struct {
        mach_msg_header_t header;
        mach_msg_body_t body;
        mach_msg_port_descriptor_t descriptor;
      } msg{};
      msg.header.msgh_bits =
          MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_COPY_SEND) |
          MACH_MSGH_BITS_COMPLEX;
      msg.header.msgh_size = sizeof(msg);
      msg.header.msgh_remote_port = dest;
      msg.header.msgh_local_port = reply_send.get();
      msg.header.msgh_id = kChannelMacHandshakeMsgId;
      msg.body.msgh_descriptor_count = 1;
      msg.descriptor.name = extra_send.get();
      msg.descriptor.disposition = MACH_MSG_TYPE_COPY_SEND;
      msg.descriptor.type = MACH_MSG_PORT_DESCRIPTOR;
      return mach_msg(&msg.header, MACH_SEND_MSG, sizeof(msg), 0,
                      MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    });
    EXPECT_EQ(0u, get_msg_count(reply_receive.get()));
    EXPECT_EQ(1u, get_send_refs(reply_send.get()));
    EXPECT_EQ(1u, get_send_refs(extra_send.get()));
  }

  // Handshake carrying a send-once reply port instead of a send right.
  {
    base::apple::ScopedMachReceiveRight reply_receive;
    ASSERT_TRUE(base::apple::CreateMachPort(&reply_receive, nullptr));
    send_and_expect_rejected([&](mach_port_t dest) {
      mach_msg_header_t msg{};
      msg.msgh_bits =
          MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
      msg.msgh_size = sizeof(msg);
      msg.msgh_remote_port = dest;
      msg.msgh_local_port = reply_receive.get();
      msg.msgh_id = kChannelMacHandshakeMsgId;
      return mach_msg(&msg, MACH_SEND_MSG, sizeof(msg), 0, MACH_PORT_NULL,
                      MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    });
  }

  // Handshake with no reply port.
  send_and_expect_rejected([](mach_port_t dest) {
    mach_msg_header_t msg{};
    msg.msgh_bits = MACH_MSGH_BITS_REMOTE(MACH_MSG_TYPE_COPY_SEND);
    msg.msgh_size = sizeof(msg);
    msg.msgh_remote_port = dest;
    msg.msgh_local_port = MACH_PORT_NULL;
    msg.msgh_id = kChannelMacHandshakeMsgId;
    return mach_msg(&msg, MACH_SEND_MSG, sizeof(msg), 0, MACH_PORT_NULL,
                    MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  });

  // Handshake whose reply port dies before the channel receives it
  // (`msgh_remote_port == MACH_PORT_DEAD`).
  send_and_expect_rejected([](mach_port_t dest) {
    base::apple::ScopedMachReceiveRight reply_receive;
    EXPECT_TRUE(base::apple::CreateMachPort(&reply_receive, nullptr));
    mach_msg_header_t msg{};
    msg.msgh_bits =
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND);
    msg.msgh_size = sizeof(msg);
    msg.msgh_remote_port = dest;
    msg.msgh_local_port = reply_receive.get();
    msg.msgh_id = kChannelMacHandshakeMsgId;
    return mach_msg(&msg, MACH_SEND_MSG, sizeof(msg), 0, MACH_PORT_NULL,
                    MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  });
}

// Starts a pair of connected channels where `client_endpoint` (the send-right
// end) and `server_endpoint` (the receive-right end) may carry a peer process
// requirement. Returns whether the server's message was dispatched to the
// client without the client's channel reporting an error.
namespace {

enum class RequirementResult { kMessageDispatched, kChannelError };

RequirementResult RunPeerRequirementExchange(
    PlatformChannelEndpoint client_endpoint,
    PlatformChannelEndpoint server_endpoint) {
  CallbackChannelDelegate client_delegate;
  scoped_refptr<Channel> client = Channel::Create(
      &client_delegate, ConnectionParams(std::move(client_endpoint)),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  client->Start();

  CallbackChannelDelegate server_delegate;
  scoped_refptr<Channel> server = Channel::Create(
      &server_delegate, ConnectionParams(std::move(server_endpoint)),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  server->Start();

  // The receive-right (server) end validates the send-right (client) end during
  // the handshake, so watch both ends for an error.
  bool got_message = false;
  bool got_error = false;
  base::RunLoop loop;
  auto quit = loop.QuitClosure();
  client_delegate.set_on_message(base::BindLambdaForTesting([&]() {
    got_message = true;
    quit.Run();
  }));
  client_delegate.set_on_error(base::BindLambdaForTesting([&]() {
    got_error = true;
    quit.Run();
  }));
  server_delegate.set_on_error(base::BindLambdaForTesting([&]() {
    got_error = true;
    quit.Run();
  }));

  server->Write(Channel::Message::CreateMessage(0, 0));
  loop.Run();

  client->ShutDown();
  server->ShutDown();
  base::RunLoop().RunUntilIdle();

  if (got_error) {
    return RequirementResult::kChannelError;
  }
  CHECK(got_message);
  return RequirementResult::kMessageDispatched;
}

}  // namespace

TEST(ChannelTest, PeerProcessRequirementMet) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  PlatformChannelEndpoint client_endpoint =
      platform_channel.TakeLocalEndpoint();
  client_endpoint.set_peer_process_requirement(
      base::mac::ProcessRequirement::AlwaysMatchesForTesting());

  EXPECT_EQ(RequirementResult::kMessageDispatched,
            RunPeerRequirementExchange(std::move(client_endpoint),
                                       platform_channel.TakeRemoteEndpoint()));
}

TEST(ChannelTest, PeerProcessRequirementUnmetOnSendRight) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  PlatformChannelEndpoint client_endpoint =
      platform_channel.TakeLocalEndpoint();
  client_endpoint.set_peer_process_requirement(
      base::mac::ProcessRequirement::NeverMatchesForTesting());

  EXPECT_EQ(RequirementResult::kChannelError,
            RunPeerRequirementExchange(std::move(client_endpoint),
                                       platform_channel.TakeRemoteEndpoint()));
}

TEST(ChannelTest, PeerProcessRequirementUnmetOnReceiveRight) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  PlatformChannelEndpoint server_endpoint =
      platform_channel.TakeRemoteEndpoint();
  server_endpoint.set_peer_process_requirement(
      base::mac::ProcessRequirement::NeverMatchesForTesting());

  EXPECT_EQ(RequirementResult::kChannelError,
            RunPeerRequirementExchange(platform_channel.TakeLocalEndpoint(),
                                       std::move(server_endpoint)));
}

// Mirror of PeerProcessRequirementMet for the receive-right end: when the
// endpoint that receives the handshake carries a requirement the handshake
// sender satisfies, the exchange succeeds. This is the symmetric accept path
// to PeerProcessRequirementUnmetOnReceiveRight.
TEST(ChannelTest, PeerProcessRequirementMetOnReceiveRight) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  PlatformChannelEndpoint server_endpoint =
      platform_channel.TakeRemoteEndpoint();
  server_endpoint.set_peer_process_requirement(
      base::mac::ProcessRequirement::AlwaysMatchesForTesting());

  EXPECT_EQ(RequirementResult::kMessageDispatched,
            RunPeerRequirementExchange(platform_channel.TakeLocalEndpoint(),
                                       std::move(server_endpoint)));
}

// A peer that completes the channel handshake but never sends a message that
// satisfies the requirement (for example, a process squatting the bootstrap
// name that stalls on purpose) must not hold the channel open indefinitely.
// After kPeerValidationTimeout (see channel_mac.cc) the client fails closed.
TEST(ChannelTest, PeerProcessRequirementTimesOutWhenPeerSilent) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO,
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  PlatformChannel platform_channel;

  PlatformChannelEndpoint client_endpoint =
      platform_channel.TakeLocalEndpoint();
  client_endpoint.set_peer_process_requirement(
      base::mac::ProcessRequirement::AlwaysMatchesForTesting());

  CallbackChannelDelegate client_delegate;
  scoped_refptr<Channel> client = Channel::Create(
      &client_delegate, ConnectionParams(std::move(client_endpoint)),
      Channel::HandlePolicy::kAcceptHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  client->Start();

  // Keep the receive-right end alive but never create a channel on it, so the
  // peer stays silent and is never authenticated. Holding the endpoint keeps
  // the client's send right from going dead (which would error via a different
  // path), isolating the validation-timeout behavior under test.
  PlatformChannelEndpoint server_endpoint =
      platform_channel.TakeRemoteEndpoint();

  bool got_error = false;
  client_delegate.set_on_error(
      base::BindLambdaForTesting([&]() { got_error = true; }));

  // Advance past the validation deadline; the client should fail closed.
  task_environment.FastForwardBy(base::Seconds(15));

  EXPECT_TRUE(got_error);

  client->ShutDown();
  base::RunLoop().RunUntilIdle();
}
#endif  // BUILDFLAG(IS_MAC)

TEST(ChannelTest, ShutDownStress) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  // Create a second IO thread for Channel B.
  base::Thread peer_thread("channel_b_io");
  peer_thread.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0));

  // Create two channels, A and B, which run on different threads.
  PlatformChannel platform_channel;

  CallbackChannelDelegate delegate_a;
  scoped_refptr<Channel> channel_a = Channel::Create(
      &delegate_a, ConnectionParams(platform_channel.TakeLocalEndpoint()),
      Channel::HandlePolicy::kRejectHandles,
      task_environment.GetMainThreadTaskRunner());
  channel_a->Start();

  scoped_refptr<Channel> channel_b = Channel::Create(
      nullptr, ConnectionParams(platform_channel.TakeRemoteEndpoint()),
      Channel::HandlePolicy::kRejectHandles, peer_thread.task_runner());
  channel_b->Start();

  base::WaitableEvent go_event;

  // Warm up the channel to ensure that A and B are connected, then quit.
  {
    base::RunLoop run_loop;
    delegate_a.set_on_message(run_loop.QuitClosure());
    channel_b->Write(Channel::Message::CreateMessage(0, 0));
    run_loop.Run();
  }

  // Block the peer thread while some tasks are queued up from the test main
  // thread.
  peer_thread.task_runner()->PostTask(FROM_HERE,
                                      go_event.GetWaitCallbackForTesting());

  // First, write some messages for Channel B.
  for (int i = 0; i < 500; ++i) {
    channel_b->Write(Channel::Message::CreateMessage(0, 0));
  }

  // Then shut down channel B.
  channel_b->ShutDown();

  // Un-block the peer thread.
  go_event.Signal();

  // And then flood the channel with messages. This will suss out data races
  // during Channel B's shutdown, since Writes can happen across threads
  // without a PostTask.
  for (int i = 0; i < 1000; ++i) {
    channel_b->Write(Channel::Message::CreateMessage(0, 0));
  }

  // Explicitly join the thread to wait for pending tasks, which may reference
  // stack variables, to complete.
  peer_thread.Stop();
}

class CallbackIpczChannelDelegate : public Channel::Delegate {
 public:
  using OnMessageCallback =
      base::OnceCallback<void(const void* payload,
                              size_t payload_size,
                              scoped_refptr<ipcz_driver::Envelope> envelope)>;
  CallbackIpczChannelDelegate() = default;

  CallbackIpczChannelDelegate(const CallbackChannelDelegate&) = delete;
  CallbackIpczChannelDelegate& operator=(const CallbackChannelDelegate&) =
      delete;

  bool IsIpczTransport() const override { return true; }

  void OnChannelMessage(
      const void* payload,
      size_t payload_size,
      std::vector<PlatformHandle> handles,
      scoped_refptr<ipcz_driver::Envelope> envelope) override {
    if (on_message_) {
      std::move(on_message_).Run(payload, payload_size, std::move(envelope));
    }
  }

  void OnChannelError(Channel::Error error) override { has_error_ = true; }

  void set_on_message(OnMessageCallback on_message) {
    on_message_ = std::move(on_message);
  }

  bool has_error() const { return has_error_; }

 private:
  OnMessageCallback on_message_;
  bool has_error_ = false;
};

// For a few ipcz message header sizes checks that sending the message results
// in OnChannelMessage() getting called on the delegate at the receiver side.
// Note: While this test emulates sending behavior of old clients, it does not
// emulate old receiving behaviors.
TEST(ChannelTest, IpczHeaderCompatibilityTest) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list;
  if (Channel::SupportsMultipleNotifiers()) {
    // The test constructs messages as if the feature is enabled. Enable the
    // feature to match behavior on the receiving side.
    scoped_feature_list.InitAndEnableFeature(mojo::core::kMojoUseEventFd);
  }
#endif

  // The delegate is created before the task environment, because it will be
  // notified when the channel is destructed, which happens when the task
  // environment is shut down.
  CallbackIpczChannelDelegate receiver_delegate;
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  scoped_refptr<Channel> channel =
      Channel::Create(&receiver_delegate,
                      ConnectionParams(platform_channel.TakeRemoteEndpoint()),
                      Channel::HandlePolicy::kAcceptHandles,
                      base::SingleThreadTaskRunner::GetCurrentDefault());
  channel->Start();

  // There can be a discrepancy between the header version in the sender and the
  // receiver. However, header size is required to be strictly increasing at
  // each change, so we test 3 cases here:
  // - The header is smaller than the current one: the sender is outdated
  // - Sender and receiver versions match
  // - The sender is ahead of the receiver
  //
  // In all cases, the message should be correctly received, and not corrupted.
  [[maybe_unused]] uint32_t channel_sequence_number = 0;
  for (size_t actual_header_size :
       {Channel::Message::kMinIpczHeaderSize,
        sizeof(Channel::Message::IpczHeader),
        sizeof(Channel::Message::IpczHeader) + 12}) {
    bool got_message = false;
    size_t size_hint = 0;
    std::vector<char> message(actual_header_size + 100, 'a');
    auto* header = UNSAFE_TODO(
        reinterpret_cast<Channel::Message::IpczHeader*>(message.data()));

    header->size = actual_header_size;
    header->num_handles = 0;
    header->num_bytes = static_cast<uint32_t>(message.size());
    if (Channel::Message::IsAtLeastV2(*header)) {
      header->v2.creation_timeticks_us =
          (base::TimeTicks::Now() - base::TimeTicks()).InMicroseconds();
    }

    if (Channel::Message::IsExperimentalV3(*header)) {
      Channel::Message::SetType(*header, Channel::Message::MessageType::NORMAL);
      Channel::Message::SetChannelSequenceNumber(*header,
                                                 ++channel_sequence_number);
    }

    auto on_message = [&](const void* payload, size_t payload_size,
                          scoped_refptr<ipcz_driver::Envelope> envelope) {
      got_message = true;
      EXPECT_EQ(100u, payload_size);
      UNSAFE_TODO(EXPECT_EQ(
          0,
          memcmp(payload, message.data() + actual_header_size, payload_size)));
    };
    receiver_delegate.set_on_message(base::BindLambdaForTesting(on_message));

    EXPECT_EQ(Channel::DispatchResult::kOK,
              channel->TryDispatchMessage(base::span<const char>(message),
                                          &size_hint));
    EXPECT_TRUE(got_message);
    EXPECT_FALSE(receiver_delegate.has_error());
    if (receiver_delegate.has_error()) {
      break;
    }
  }

  channel->ShutDown();
}

namespace {

class TestEnvelope : public ipcz_driver::Envelope {
 public:
  TestEnvelope() = default;

  base::WeakPtr<TestEnvelope> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 protected:
  ~TestEnvelope() override = default;

 private:
  base::WeakPtrFactory<TestEnvelope> weak_factory_{this};
};

}  // namespace

// Sends an ipcz message (in the oldest format) and expects OnChannelMessage()
// to be called on the delegate at the receiver side.
TEST(ChannelTest, TryDispatchMessageWithEnvelope) {
  // The delegate is created before the task environment, because it will be
  // notified when the channel is destructed, which happens when the task
  // environment is shut down.
  CallbackIpczChannelDelegate receiver_delegate;
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  scoped_refptr<Channel> channel =
      Channel::Create(&receiver_delegate,
                      ConnectionParams(platform_channel.TakeRemoteEndpoint()),
                      Channel::HandlePolicy::kAcceptHandles,
                      base::SingleThreadTaskRunner::GetCurrentDefault());
  channel->Start();

  {
    bool got_message = false;
    size_t size_hint = 0;
    std::vector<char> message(Channel::Message::kMinIpczHeaderSize + 100, 'a');
    auto* header = UNSAFE_TODO(
        reinterpret_cast<Channel::Message::IpczHeader*>(message.data()));

    header->size = Channel::Message::kMinIpczHeaderSize;
    header->num_handles = 0;
    header->num_bytes = static_cast<uint32_t>(message.size());

    scoped_refptr<TestEnvelope> test_envelope =
        base::MakeRefCounted<TestEnvelope>();
    base::WeakPtr<TestEnvelope> weak_envelope = test_envelope->GetWeakPtr();
    auto on_message = [&](const void* payload, size_t payload_size,
                          scoped_refptr<ipcz_driver::Envelope> envelope) {
      got_message = true;
      EXPECT_EQ(100u, payload_size);
      UNSAFE_TODO(EXPECT_EQ(
          0,
          memcmp(payload, message.data() + Channel::Message::kMinIpczHeaderSize,
                 payload_size)));
      EXPECT_EQ(envelope.get(), weak_envelope.get());
    };
    receiver_delegate.set_on_message(base::BindLambdaForTesting(on_message));

    EXPECT_EQ(Channel::DispatchResult::kOK,
              channel->TryDispatchMessage(
                  base::span<const char>(message), std::nullopt,
                  std::move(test_envelope), &size_hint));
    EXPECT_TRUE(got_message);
    EXPECT_FALSE(receiver_delegate.has_error());
  }

  channel->ShutDown();
}

#if BUILDFLAG(IS_WIN)
// Exercises ChannelWin's delayed-write path: a Write() before Start() is queued
// and issued from StartOnIOThread(). When the peer is already gone that write
// fails synchronously; ChannelWin must then set reject_writes_ so later
// messages are dropped rather than queued behind the failed one, and let the
// initial ReadMore() report the disconnect exactly once. Other platforms issue
// the write immediately and report errors through different paths, so the
// single-error expectation is only meaningful on Windows.
TEST(ChannelTest, WriteBeforeStartOnDisconnectedChannelReportsSingleError) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  PlatformChannel platform_channel;

  // Close the remote endpoint before starting the channel so that both the
  // delayed write and initial read in StartOnIOThread() see a disconnected
  // peer.
  std::ignore = platform_channel.TakeRemoteEndpoint();

  base::RunLoop error_loop;
  CountingChannelDelegate delegate(base::DoNothing(), error_loop.QuitClosure());
  scoped_refptr<Channel> channel = Channel::Create(
      &delegate, ConnectionParams(platform_channel.TakeLocalEndpoint()),
      Channel::HandlePolicy::kRejectHandles,
      base::SingleThreadTaskRunner::GetCurrentDefault());

  channel->Write(CreateDefaultMessage(false));
  channel->Start();
  error_loop.Run();

  // Subsequent writes after the initial write failure should be rejected
  // without reporting additional channel errors. Note that this only guards
  // against a second OnChannelError(); whether the message was dropped or
  // merely queued behind the failed one is not observable through the public
  // Channel interface.
  channel->Write(CreateDefaultMessage(false));
  channel->ShutDown();

  base::RunLoop shutdown_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, shutdown_loop.QuitClosure());
  shutdown_loop.Run();

  EXPECT_EQ(1u, delegate.error_count_);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace mojo::core
