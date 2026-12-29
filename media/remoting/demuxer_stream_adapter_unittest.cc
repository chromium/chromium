// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/remoting/demuxer_stream_adapter.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "media/base/decoder_buffer.h"
#include "media/base/demuxer_stream.h"
#include "media/mojo/mojom/media_types.mojom.h"
#include "media/remoting/fake_media_resource.h"
#include "media/remoting/fake_remoter.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using openscreen::cast::RpcMessenger;
using testing::_;
using testing::Invoke;
using testing::Return;

namespace media {
namespace remoting {

class MockDemuxerStreamAdapter {
 public:
  MockDemuxerStreamAdapter(
      scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> media_task_runner,
      const std::string& name,
      DemuxerStream* demuxer_stream,
      mojo::PendingRemote<mojom::RemotingDataStreamSender> stream_sender_remote,
      mojo::ScopedDataPipeProducerHandle producer_handle) {
    rpc_messenger_ = std::make_unique<RpcMessenger>(
        [cb =
             base::BindRepeating(&MockDemuxerStreamAdapter::OnSendMessageToSink,
                                 weak_factory_.GetWeakPtr())](
            std::vector<uint8_t> message) { cb.Run(std::move(message)); });
    demuxer_stream_adapter_ = std::make_unique<DemuxerStreamAdapter>(
        std::move(main_task_runner), std::move(media_task_runner), name,
        demuxer_stream, rpc_messenger_->GetWeakPtr(),
        rpc_messenger_->GetUniqueHandle(), std::move(stream_sender_remote),
        std::move(producer_handle),
        base::BindOnce(&MockDemuxerStreamAdapter::OnError,
                       weak_factory_.GetWeakPtr()));

    // Faking initialization with random callback handle to start mojo watcher.
    demuxer_stream_adapter_->Initialize(3);
  }

  MockDemuxerStreamAdapter(const MockDemuxerStreamAdapter&) = delete;
  MockDemuxerStreamAdapter& operator=(const MockDemuxerStreamAdapter&) = delete;

  ~MockDemuxerStreamAdapter() {
    // Make sure unit tests that did not expect errors did not cause any errors.
    EXPECT_TRUE(errors_.empty());
  }

  int rpc_handle() const { return demuxer_stream_adapter_->rpc_handle(); }

  base::WeakPtr<MockDemuxerStreamAdapter> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void DoDuplicateInitialize() { demuxer_stream_adapter_->Initialize(999); }

  void TakeErrors(std::vector<StopTrigger>* errors) {
    errors->swap(errors_);
    errors_.clear();
  }

  // Fake to signal that it's in reading state.
  void FakeReadUntil(int read_until_count, int callback_handle) {
    std::unique_ptr<openscreen::cast::RpcMessage> rpc(
        new openscreen::cast::RpcMessage());
    rpc->set_handle(rpc_handle());
    rpc->set_proc(openscreen::cast::RpcMessage::RPC_DS_READUNTIL);
    auto* read_message = rpc->mutable_demuxerstream_readuntil_rpc();
    read_message->set_callback_handle(
        callback_handle);  // Given an unique callback handle.
    read_message->set_count(read_until_count);  // Request 1 frame

    demuxer_stream_adapter_->OnReceivedRpc(std::move(rpc));
  }
  void OnNewBuffer(scoped_refptr<DecoderBuffer> frame) {
    demuxer_stream_adapter_->OnNewBuffer(DemuxerStream::kOk, frame);
  }

  void SignalFlush(bool flush) { demuxer_stream_adapter_->SignalFlush(flush); }

  openscreen::cast::RpcMessage* last_received_rpc() const {
    return last_received_rpc_.get();
  }

  void ResetLastReceivedRpc() { last_received_rpc_.reset(); }

 private:
  void OnSendMessageToSink(std::vector<uint8_t> message) {
    last_received_rpc_ = std::make_unique<openscreen::cast::RpcMessage>();
    CHECK(last_received_rpc_->ParseFromArray(message.data(), message.size()));
  }

  void OnError(StopTrigger stop_trigger) { errors_.push_back(stop_trigger); }

  std::unique_ptr<RpcMessenger> rpc_messenger_;
  std::unique_ptr<DemuxerStreamAdapter> demuxer_stream_adapter_;
  std::unique_ptr<openscreen::cast::RpcMessage> last_received_rpc_;

  std::vector<StopTrigger> errors_;

  base::WeakPtrFactory<MockDemuxerStreamAdapter> weak_factory_{this};
};

class DemuxerStreamAdapterTest : public ::testing::Test {
 public:
  DemuxerStreamAdapterTest() = default;

  DemuxerStreamAdapterTest(const DemuxerStreamAdapterTest&) = delete;
  DemuxerStreamAdapterTest& operator=(const DemuxerStreamAdapterTest&) = delete;

  ~DemuxerStreamAdapterTest() override = default;

  void SetUpDataPipe() {
    constexpr size_t kDataPipeCapacity = 256;
    demuxer_stream_ = std::make_unique<FakeDemuxerStream>(true);  // audio.
    const MojoCreateDataPipeOptions data_pipe_options{
        sizeof(MojoCreateDataPipeOptions), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1,
        kDataPipeCapacity};
    mojo::PendingRemote<mojom::RemotingDataStreamSender> stream_sender;
    mojo::ScopedDataPipeProducerHandle producer_end;
    mojo::ScopedDataPipeConsumerHandle consumer_end;
    CHECK_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(&data_pipe_options,
                                                  producer_end, consumer_end));

    data_stream_sender_ = std::make_unique<FakeRemotingDataStreamSender>(
        stream_sender.InitWithNewPipeAndPassReceiver(),
        std::move(consumer_end));
    demuxer_stream_adapter_ = std::make_unique<MockDemuxerStreamAdapter>(
        task_environment_.GetMainThreadTaskRunner(),
        task_environment_.GetMainThreadTaskRunner(), "test",
        demuxer_stream_.get(), std::move(stream_sender),
        std::move(producer_end));
    // DemuxerStreamAdapter constructor posts task to main thread to
    // register MessageReceiverCallback. Therefore it should call
    // RunPendingTasks() to make sure task is executed.
    RunPendingTasks();
  }

  void TearDown() override { base::RunLoop().RunUntilIdle(); }

  void RunPendingTasks() { base::RunLoop().RunUntilIdle(); }

 protected:
  void SetUp() override { SetUpDataPipe(); }

  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<FakeDemuxerStream> demuxer_stream_;
  std::unique_ptr<FakeRemotingDataStreamSender> data_stream_sender_;
  std::unique_ptr<MockDemuxerStreamAdapter> demuxer_stream_adapter_;
};

TEST_F(DemuxerStreamAdapterTest, SingleReadUntil) {
  // Read will be called once since it doesn't return frame buffer in the dummy
  // implementation.
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(1);

  demuxer_stream_adapter_->FakeReadUntil(3, 999);
  RunPendingTasks();
}

TEST_F(DemuxerStreamAdapterTest, MultiReadUntil) {
  // Read will be called once since it doesn't return frame buffer in the dummy
  // implementation, and 2nd one will not proceed when there is ongoing read.
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(1);

  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();

  demuxer_stream_adapter_->FakeReadUntil(2, 101);
  RunPendingTasks();
}

TEST_F(DemuxerStreamAdapterTest, WriteOneFrameSmallerThanCapacity) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(1);
  // Sends a frame with size 50 bytes, pts = 1 and key frame.
  demuxer_stream_->CreateFakeFrame(50, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 999);
  RunPendingTasks();

  // Checks if it's sent to consumer side and data is correct
  ASSERT_EQ(data_stream_sender_->send_frame_count(), 1U);
  ASSERT_TRUE(data_stream_sender_->ValidateFrameBuffer(0, 50, true, 1));
  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  ASSERT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  ASSERT_EQ(last_rpc->handle(), 999);
  data_stream_sender_->ResetHistory();
}

TEST_F(DemuxerStreamAdapterTest, WriteOneFrameLargerThanCapacity) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(1);
  // Sends a frame with size 800 bytes, pts = 1 and key frame.
  demuxer_stream_->CreateFakeFrame(800, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 999);
  RunPendingTasks();

  // Checks if it's sent to consumer side and data is correct
  ASSERT_EQ(data_stream_sender_->send_frame_count(), 1U);
  ASSERT_TRUE(data_stream_sender_->ValidateFrameBuffer(0, 800, true, 1));
  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  ASSERT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  ASSERT_EQ(last_rpc->handle(), 999);
  data_stream_sender_->ResetHistory();
}

TEST_F(DemuxerStreamAdapterTest, SendFrameAndSignalFlushMix) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(4);
  // Sends a frame with size 50 bytes, pts = 1 and key frame.
  demuxer_stream_->CreateFakeFrame(50, true, 1 /* pts */);
  // Issues ReadUntil request with frame count up to 1 (fetch #0).
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_EQ(data_stream_sender_->send_frame_count(), 1U);
  ASSERT_TRUE(data_stream_sender_->ValidateFrameBuffer(0, 50, true, 1));
  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  ASSERT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  ASSERT_EQ(last_rpc->handle(), 100);
  data_stream_sender_->ResetHistory();

  // Sends two frames with size 100 + 150 bytes
  demuxer_stream_->CreateFakeFrame(100, false, 2 /* pts */);
  demuxer_stream_->CreateFakeFrame(150, false, 3 /* pts */);
  // Issues ReadUntil request with frame count up to 3 (fetch #1 and #2).
  demuxer_stream_adapter_->FakeReadUntil(3, 101);
  RunPendingTasks();
  ASSERT_EQ(data_stream_sender_->send_frame_count(), 2U);
  ASSERT_TRUE(data_stream_sender_->ValidateFrameBuffer(0, 100, false, 2));
  ASSERT_TRUE(data_stream_sender_->ValidateFrameBuffer(1, 150, false, 3));
  last_rpc = demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  ASSERT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  ASSERT_EQ(last_rpc->handle(), 101);
  data_stream_sender_->ResetHistory();

  // Signal flush
  ASSERT_EQ(data_stream_sender_->cancel_in_flight_count(), 0U);
  demuxer_stream_adapter_->SignalFlush(true);
  RunPendingTasks();
  ASSERT_EQ(data_stream_sender_->cancel_in_flight_count(), 1U);

  // ReadUntil request after flush signaling should be ignored.
  demuxer_stream_->CreateFakeFrame(100, false, 4 /* pts */);
  demuxer_stream_->CreateFakeFrame(100, false, 5 /* pts */);
  // Issues ReadUntil request with frame count up to 5 (fetch #3 and #4).
  demuxer_stream_adapter_->FakeReadUntil(5, 102);
  RunPendingTasks();
  ASSERT_EQ(data_stream_sender_->send_frame_count(), 0U);

  // Signal flush done
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();
  ASSERT_EQ(data_stream_sender_->cancel_in_flight_count(), 1U);
  data_stream_sender_->ResetHistory();

  // Re-issues ReadUntil request with frame count up to 4 (fetch #3).
  demuxer_stream_adapter_->FakeReadUntil(4, 103);
  RunPendingTasks();
  ASSERT_EQ(data_stream_sender_->send_frame_count(), 1U);
  ASSERT_TRUE(data_stream_sender_->ValidateFrameBuffer(0, 100, false, 4));
  last_rpc = demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  ASSERT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  ASSERT_EQ(last_rpc->handle(), 103);
  data_stream_sender_->ResetHistory();
}

TEST_F(DemuxerStreamAdapterTest, DuplicateInitializeCausesFatalError) {
  std::vector<StopTrigger> errors;
  demuxer_stream_adapter_->TakeErrors(&errors);
  ASSERT_TRUE(errors.empty());

  demuxer_stream_adapter_->DoDuplicateInitialize();
  demuxer_stream_adapter_->TakeErrors(&errors);
  ASSERT_EQ(1u, errors.size());
  EXPECT_EQ(PEERS_OUT_OF_SYNC, errors[0]);
}

TEST_F(DemuxerStreamAdapterTest, ClosingMessagePipeCausesMojoDisconnected) {
  std::vector<StopTrigger> errors;
  demuxer_stream_adapter_->TakeErrors(&errors);
  ASSERT_TRUE(errors.empty());

  // Closes one end of mojo message pipes.
  data_stream_sender_.reset();
  RunPendingTasks();  // Allow notification from mojo to propagate.

  demuxer_stream_adapter_->TakeErrors(&errors);
  ASSERT_EQ(1u, errors.size());
  EXPECT_EQ(MOJO_DISCONNECTED, errors[0]);
}

TEST_F(DemuxerStreamAdapterTest, ClosingDataPipeCausesWriteError) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(1);

  std::vector<StopTrigger> errors;
  demuxer_stream_adapter_->TakeErrors(&errors);
  ASSERT_TRUE(errors.empty());

  // Closes the consumer end of the data pipe.
  data_stream_sender_->CloseDataPipe();
  demuxer_stream_->CreateFakeFrame(100, true /* key frame */, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 999);
  RunPendingTasks();  // Allow notification from mojo to propagate.

  demuxer_stream_adapter_->TakeErrors(&errors);
  ASSERT_EQ(1u, errors.size());
  EXPECT_EQ(DATA_PIPE_WRITE_ERROR, errors[0]);
}

namespace {

struct RecordedFrame {
  bool is_eos = false;
  std::vector<uint8_t> data;
  int64_t timestamp_ms = 0;
  bool is_key_frame = false;
};

struct PendingSendFrame {
  bool is_eos = false;
  uint32_t expected_bytes = 0;
  int64_t timestamp_ms = 0;
  bool is_key_frame = false;
  mojom::RemotingDataStreamSender::SendFrameCallback callback;
};

// Test stream sender that lets tests explicitly control when Mojo data pipe
// bytes are drained and when SendFrame() callbacks are resolved.
class ControllableRemotingDataStreamSender final
    : public mojom::RemotingDataStreamSender {
 public:
  ControllableRemotingDataStreamSender(
      mojo::PendingReceiver<mojom::RemotingDataStreamSender> stream_sender,
      mojo::ScopedDataPipeConsumerHandle consumer_handle)
      : receiver_(this, std::move(stream_sender)),
        consumer_handle_(std::move(consumer_handle)) {}

  ControllableRemotingDataStreamSender(
      const ControllableRemotingDataStreamSender&) = delete;
  ControllableRemotingDataStreamSender& operator=(
      const ControllableRemotingDataStreamSender&) = delete;

  ~ControllableRemotingDataStreamSender() override = default;

  // mojom::RemotingDataStreamSender implementation.
  void SendFrame(mojom::DecoderBufferPtr buffer,
                 SendFrameCallback callback) override {
    EXPECT_TRUE(pending_frames_.empty())
        << "Multiple concurrent SendFrame() calls violate single-flight "
           "contract";
    PendingSendFrame pending;
    if (buffer->is_eos()) {
      pending.is_eos = true;
    } else {
      const auto& data = buffer->get_data();
      pending.expected_bytes = data->data_size;
      pending.timestamp_ms = data->timestamp.InMilliseconds();
      pending.is_key_frame = data->is_key_frame;
    }
    pending.callback = std::move(callback);
    pending_frames_.push_back(std::move(pending));
  }

  void CancelInFlightData() override { ++cancel_in_flight_count_; }

  size_t ReadAvailableBytes() {
    size_t total_read = 0;
    std::array<uint8_t, 4096> scratch;
    while (true) {
      size_t bytes_read = 0;
      MojoResult result = consumer_handle_->ReadData(MOJO_READ_DATA_FLAG_NONE,
                                                     scratch, bytes_read);
      if (result != MOJO_RESULT_OK) {
        break;
      }
      current_read_bytes_.insert(current_read_bytes_.end(), scratch.begin(),
                                 scratch.begin() + bytes_read);
      total_read += bytes_read;
    }
    return total_read;
  }

  void DrainCurrentFrameAndAck(base::RepeatingClosure run_pending_tasks,
                               bool enqueued = true) {
    ASSERT_FALSE(pending_frames_.empty());
    PendingSendFrame pending = std::move(pending_frames_.front());
    pending_frames_.pop_front();

    if (!pending.is_eos) {
      constexpr int kMaxIterations = 1000;
      for (int i = 0; i < kMaxIterations &&
                      current_read_bytes_.size() < pending.expected_bytes;
           ++i) {
        ReadAvailableBytes();
        run_pending_tasks.Run();
      }
      ReadAvailableBytes();
      EXPECT_EQ(current_read_bytes_.size(), pending.expected_bytes);
    }

    RecordedFrame recorded;
    recorded.is_eos = pending.is_eos;
    recorded.timestamp_ms = pending.timestamp_ms;
    recorded.is_key_frame = pending.is_key_frame;
    if (!pending.is_eos) {
      const size_t take =
          std::min<size_t>(current_read_bytes_.size(), pending.expected_bytes);
      recorded.data.assign(current_read_bytes_.begin(),
                           current_read_bytes_.begin() + take);
      current_read_bytes_.erase(current_read_bytes_.begin(),
                                current_read_bytes_.begin() + take);
    }
    recorded_frames_.push_back(std::move(recorded));

    std::move(pending.callback).Run(enqueued);
    run_pending_tasks.Run();
  }

  bool has_pending_send_frame() const { return !pending_frames_.empty(); }
  size_t pending_frame_count() const { return pending_frames_.size(); }
  uint32_t cancel_in_flight_count() const { return cancel_in_flight_count_; }
  const std::vector<RecordedFrame>& recorded_frames() const {
    return recorded_frames_;
  }
  size_t current_read_bytes_size() const { return current_read_bytes_.size(); }

 private:
  mojo::Receiver<mojom::RemotingDataStreamSender> receiver_;
  mojo::ScopedDataPipeConsumerHandle consumer_handle_;
  base::circular_deque<PendingSendFrame> pending_frames_;
  std::vector<uint8_t> current_read_bytes_;
  std::vector<RecordedFrame> recorded_frames_;
  uint32_t cancel_in_flight_count_ = 0;
};

void ExpectPatternBytes(const std::vector<uint8_t>& data,
                        size_t expected_size) {
  ASSERT_EQ(data.size(), expected_size);
  for (size_t i = 0; i < expected_size; ++i) {
    ASSERT_EQ(data[i], static_cast<uint8_t>(i & 0xFF))
        << "Mismatch at byte offset " << i;
  }
}

}  // namespace

class DemuxerStreamAdapterControllableTest : public ::testing::Test {
 public:
  DemuxerStreamAdapterControllableTest() = default;
  DemuxerStreamAdapterControllableTest(
      const DemuxerStreamAdapterControllableTest&) = delete;
  DemuxerStreamAdapterControllableTest& operator=(
      const DemuxerStreamAdapterControllableTest&) = delete;
  ~DemuxerStreamAdapterControllableTest() override = default;

  void SetUp() override {
    constexpr size_t kDataPipeCapacity = 256;
    demuxer_stream_ = std::make_unique<FakeDemuxerStream>(true);
    const MojoCreateDataPipeOptions data_pipe_options{
        sizeof(MojoCreateDataPipeOptions), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1,
        kDataPipeCapacity};
    mojo::PendingRemote<mojom::RemotingDataStreamSender> stream_sender;
    mojo::ScopedDataPipeProducerHandle producer_end;
    mojo::ScopedDataPipeConsumerHandle consumer_end;
    CHECK_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(&data_pipe_options,
                                                  producer_end, consumer_end));

    controllable_sender_ =
        std::make_unique<ControllableRemotingDataStreamSender>(
            stream_sender.InitWithNewPipeAndPassReceiver(),
            std::move(consumer_end));
    demuxer_stream_adapter_ = std::make_unique<MockDemuxerStreamAdapter>(
        task_environment_.GetMainThreadTaskRunner(),
        task_environment_.GetMainThreadTaskRunner(), "test",
        demuxer_stream_.get(), std::move(stream_sender),
        std::move(producer_end));
    RunPendingTasks();
  }

  void TearDown() override { base::RunLoop().RunUntilIdle(); }

  void RunPendingTasks() { base::RunLoop().RunUntilIdle(); }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<FakeDemuxerStream> demuxer_stream_;
  std::unique_ptr<ControllableRemotingDataStreamSender> controllable_sender_;
  std::unique_ptr<MockDemuxerStreamAdapter> demuxer_stream_adapter_;
};

TEST_F(DemuxerStreamAdapterControllableTest,
       FlushDuringPartialWriteFollowedByEosDoesNotUseAfterFree) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _))
      .WillOnce(Invoke(demuxer_stream_.get(), &FakeDemuxerStream::FakeRead))
      .WillOnce([](uint32_t, DemuxerStream::ReadCB cb) {
        std::move(cb).Run(DemuxerStream::kOk,
                          {DecoderBuffer::CreateEOSBuffer()});
      });

  // Start sending an oversized frame (> 256-byte pipe capacity) so the write
  // pauses mid-buffer.
  demuxer_stream_->CreateFakeFrame(1024, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());
  EXPECT_EQ(controllable_sender_->current_read_bytes_size(), 0u);

  // Flush and unflush while the pipe write is still in progress.
  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();
  EXPECT_EQ(controllable_sender_->cancel_in_flight_count(), 1u);

  // Requesting the next frame returns EOS. Before the fix, this replaced
  // `pending_frame_` and freed the oversized frame while MojoDataPipeWriter
  // still held a raw_span into its payload.
  demuxer_stream_adapter_->FakeReadUntil(1, 101);
  RunPendingTasks();

  // Draining 256 bytes makes the pipe writable again and triggers
  // MojoDataPipeWriter::TryWriteData() on the remaining bytes.
  EXPECT_EQ(controllable_sender_->ReadAvailableBytes(), 256u);
  RunPendingTasks();

  // Finish draining the cancelled frame; its bytes must still be intact.
  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/false);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 1u);
  EXPECT_FALSE(controllable_sender_->recorded_frames()[0].is_eos);
  ExpectPatternBytes(controllable_sender_->recorded_frames()[0].data, 1024);

  // After the cancelled frame finishes draining, EOS is sent and acked.
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());
  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 2u);
  EXPECT_TRUE(controllable_sender_->recorded_frames()[1].is_eos);

  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  EXPECT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  EXPECT_EQ(last_rpc->handle(), 101);
  EXPECT_EQ(last_rpc->demuxerstream_readuntilcb_rpc().count(), 1u);
}

TEST_F(DemuxerStreamAdapterControllableTest,
       FlushDuringPartialWriteFollowedByFramePreservesPipeFraming) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(2);

  demuxer_stream_->CreateFakeFrame(1024, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());

  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();

  demuxer_stream_->CreateFakeFrame(512, false, 2 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 101);
  RunPendingTasks();
  EXPECT_EQ(controllable_sender_->pending_frame_count(), 1u);

  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/false);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 1u);
  ExpectPatternBytes(controllable_sender_->recorded_frames()[0].data, 1024);

  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());
  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 2u);
  ExpectPatternBytes(controllable_sender_->recorded_frames()[1].data, 512);
  EXPECT_EQ(controllable_sender_->recorded_frames()[1].timestamp_ms, 2);

  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  EXPECT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  EXPECT_EQ(last_rpc->handle(), 101);
  EXPECT_EQ(last_rpc->demuxerstream_readuntilcb_rpc().count(), 1u);
}

TEST_F(DemuxerStreamAdapterControllableTest,
       FlushAfterPipeWriteBeforeSendAckDoesNotPrematurelyFreeNextFrame) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(2);

  // Send a small frame that fits completely in the 256-byte pipe, so
  // MojoDataPipeWriter finishes synchronously while SendFrame() stays pending.
  demuxer_stream_->CreateFakeFrame(100, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());

  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();

  // Queue an oversized second frame and request a read while F1's SendFrame
  // callback is still unacked.
  demuxer_stream_->CreateFakeFrame(1024, true, 2 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 101);
  RunPendingTasks();
  EXPECT_EQ(controllable_sender_->pending_frame_count(), 1u);

  // Ack F1. F2 must start only after F1 has completely finished.
  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/false);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 1u);
  ExpectPatternBytes(controllable_sender_->recorded_frames()[0].data, 100);

  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());
  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 2u);
  ExpectPatternBytes(controllable_sender_->recorded_frames()[1].data, 1024);
  EXPECT_EQ(controllable_sender_->recorded_frames()[1].timestamp_ms, 2);

  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  EXPECT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  EXPECT_EQ(last_rpc->handle(), 101);
  EXPECT_EQ(last_rpc->demuxerstream_readuntilcb_rpc().count(), 1u);
}

TEST_F(DemuxerStreamAdapterControllableTest,
       DoubleFlushDuringPartialWriteResumesCleanly) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(2);

  demuxer_stream_->CreateFakeFrame(1024, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());
  demuxer_stream_adapter_->ResetLastReceivedRpc();

  // Flush, request a read, then flush a second time before F1 drains.
  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  demuxer_stream_adapter_->FakeReadUntil(1, 101);
  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();

  // Drain F1. Because request 101 was flushed away, no demuxer read or callback
  // should happen.
  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/false);
  EXPECT_FALSE(controllable_sender_->has_pending_send_frame());
  EXPECT_FALSE(demuxer_stream_adapter_->last_received_rpc());

  // Subsequent ReadUntil resumes cleanly with count still starting from 0.
  demuxer_stream_->CreateFakeFrame(100, true, 2 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 102);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());

  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);
  ASSERT_EQ(controllable_sender_->recorded_frames().size(), 2u);
  ExpectPatternBytes(controllable_sender_->recorded_frames()[1].data, 100);
  EXPECT_EQ(controllable_sender_->recorded_frames()[1].timestamp_ms, 2);

  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  EXPECT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  EXPECT_EQ(last_rpc->handle(), 102);
  EXPECT_EQ(last_rpc->demuxerstream_readuntilcb_rpc().count(), 1u);
}

TEST_F(DemuxerStreamAdapterControllableTest,
       RacedFlushWithEnqueuedFrameKeepsFrameCountInSync) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(2);

  demuxer_stream_->CreateFakeFrame(100, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());

  // Flush and unflush before F1's SendFrame reply arrives, while the sender
  // had already enqueued F1 before CancelInFlightData() took effect.
  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();

  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);

  // Next ReadUntil requesting up to count 2 must advance `last_count_` to 2.
  demuxer_stream_->CreateFakeFrame(100, true, 2 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(2, 101);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());

  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);

  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  EXPECT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  EXPECT_EQ(last_rpc->handle(), 101);
  EXPECT_EQ(last_rpc->demuxerstream_readuntilcb_rpc().count(), 2u);
}

TEST_F(DemuxerStreamAdapterControllableTest,
       RacedFlushWithEnqueuedFrameSatisfiesQueuedReadUntil) {
  EXPECT_CALL(*demuxer_stream_, Read(_, _)).Times(1);

  demuxer_stream_->CreateFakeFrame(100, true, 1 /* pts */);
  demuxer_stream_adapter_->FakeReadUntil(1, 100);
  RunPendingTasks();
  ASSERT_TRUE(controllable_sender_->has_pending_send_frame());

  demuxer_stream_adapter_->SignalFlush(true);
  demuxer_stream_adapter_->SignalFlush(false);
  RunPendingTasks();

  // Receiver issues ReadUntil(1) before F1's enqueued=true reply arrives.
  demuxer_stream_adapter_->FakeReadUntil(1, 101);
  RunPendingTasks();

  controllable_sender_->DrainCurrentFrameAndAck(
      base::BindRepeating(
          &DemuxerStreamAdapterControllableTest::RunPendingTasks,
          base::Unretained(this)),
      /*enqueued=*/true);

  EXPECT_FALSE(controllable_sender_->has_pending_send_frame());
  openscreen::cast::RpcMessage* last_rpc =
      demuxer_stream_adapter_->last_received_rpc();
  ASSERT_TRUE(last_rpc);
  EXPECT_EQ(last_rpc->proc(),
            openscreen::cast::RpcMessage::RPC_DS_READUNTIL_CALLBACK);
  EXPECT_EQ(last_rpc->handle(), 101);
  EXPECT_EQ(last_rpc->demuxerstream_readuntilcb_rpc().count(), 1u);
}

}  // namespace remoting
}  // namespace media
