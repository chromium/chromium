// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_streaming/browser/receiver_session_impl.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/cast/message_port/platform_message_port.h"
#include "components/cast/message_port/test_message_port_receiver.h"
#include "components/cast_streaming/browser/common/demuxer_stream_client.h"
#include "components/cast_streaming/browser/common/streaming_initialization_info.h"
#include "components/cast_streaming/browser/public/socket_factory_getter.h"
#include "components/cast_streaming/common/public/features.h"
#include "media/base/test_helpers.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace cast_streaming {
namespace {

class ReceiverSessionImplTest : public testing::Test,
                                public mojom::DemuxerConnector,
                                public DemuxerStreamClient {
 public:
  void SetUp() override {
    SocketFactoryGetter::Set(base::BindRepeating(
        []() -> network::mojom::SocketFactory* { return nullptr; }));
    std::unique_ptr<cast_api_bindings::MessagePort> receiver_port;
    cast_api_bindings::CreatePlatformMessagePortPair(&sender_port_,
                                                     &receiver_port);
    sender_port_->SetReceiver(&sender_receiver_);
    session_ = std::make_unique<ReceiverSessionImpl>(
        ReceiverConfig(), base::ReturnValueOnce(std::move(receiver_port)),
        nullptr);
    mojo::AssociatedRemote<mojom::DemuxerConnector> connector;
    connector_receiver_.Bind(
        connector.BindNewEndpointAndPassDedicatedReceiver());
    if (IsCastRemotingEnabled()) {
      mojo::AssociatedRemote<mojom::RendererController> controller;
      controller_receiver_ =
          controller.BindNewEndpointAndPassDedicatedReceiver();
      session_->StartStreamingAsync(std::move(connector),
                                    std::move(controller));
    } else {
      session_->StartStreamingAsync(std::move(connector));
    }
    task_environment_.RunUntilIdle();
  }

  void TearDown() override {
    session_.reset();
    SocketFactoryGetter::Clear();
  }

  void EnableReceiver(EnableReceiverCallback callback) override {
    std::move(callback).Run();
  }

  void OnStreamsInitialized(
      mojom::AudioStreamInitializationInfoPtr audio,
      mojom::VideoStreamInitializationInfoPtr video) override {
    requester_.Bind(std::move(video->buffer_requester));
  }

  void EnableBitstreamConverter(BitstreamConverterEnabledCB callback) override {
    ++bitstream_converter_calls_;
    if (defer_bitstream_converter_) {
      pending_bitstream_converter_cb_ = std::move(callback);
      return;
    }
    std::move(callback).Run(true);
  }

  void OnNoBuffersAvailable() override { ++read_requests_; }
  void OnError() override { ADD_FAILURE(); }

 protected:
  void StartStream(bool is_remoting) {
    StreamingInitializationInfo info;
    info.is_remoting = is_remoting;
    info.video_stream_info.emplace(
        media::TestVideoConfig::Normal(), nullptr,
        is_remoting ? weak_factory_.GetWeakPtr() : nullptr);
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(1024, producer, consumer));
    video_pipe_producer_ = std::move(producer);
    CastStreamingSession::Client& client = *session_;
    if (requester_) {
      client.OnSessionReinitializationPending();
      client.OnSessionReinitialization(std::move(info), std::nullopt,
                                       std::move(consumer));
    } else {
      client.OnSessionInitialization(std::move(info), std::nullopt,
                                     std::move(consumer));
    }
    task_environment_.RunUntilIdle();
    ASSERT_TRUE(requester_);
  }

  void ExpectNewPipe() {
    base::test::TestFuture<mojom::GetVideoBufferResponsePtr> response;
    requester_->GetBuffer(response.GetCallback());
    task_environment_.RunUntilIdle();
    ASSERT_TRUE(response.IsReady());
    ASSERT_TRUE(response.Get());
    ASSERT_TRUE(response.Get()->is_stream_info());
    auto consumer = std::move(response.Get()->get_stream_info()->data_pipe);
    ASSERT_TRUE(consumer.is_valid());

    // Verify bytes written to the new producer arrive on the returned consumer.
    constexpr std::array<uint8_t, 4> kPayload = {0x00, 0x00, 0x00, 0x01};
    size_t written = 0;
    ASSERT_EQ(MOJO_RESULT_OK,
              video_pipe_producer_->WriteData(
                  kPayload, MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, written));
    ASSERT_EQ(kPayload.size(), written);

    std::array<uint8_t, 4> received = {};
    size_t read = 0;
    ASSERT_EQ(
        MOJO_RESULT_OK,
        consumer->ReadData(MOJO_READ_DATA_FLAG_ALL_OR_NONE, received, read));
    EXPECT_EQ(kPayload.size(), read);
    EXPECT_EQ(kPayload, received);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME,
      base::test::TaskEnvironment::MainThreadType::IO};
  cast_api_bindings::TestMessagePortReceiver sender_receiver_;
  std::unique_ptr<cast_api_bindings::MessagePort> sender_port_;
  mojo::AssociatedReceiver<mojom::DemuxerConnector> connector_receiver_{this};
  mojo::PendingAssociatedReceiver<mojom::RendererController>
      controller_receiver_;
  mojo::Remote<mojom::VideoBufferRequester> requester_;
  mojo::ScopedDataPipeProducerHandle video_pipe_producer_;
  std::unique_ptr<ReceiverSessionImpl> session_;
  int read_requests_ = 0;
  int bitstream_converter_calls_ = 0;
  bool defer_bitstream_converter_ = false;
  BitstreamConverterEnabledCB pending_bitstream_converter_cb_;
  base::WeakPtrFactory<ReceiverSessionImplTest> weak_factory_{this};
};

TEST_F(ReceiverSessionImplTest, RemotingWaitsForRendererRead) {
  StartStream(/*is_remoting=*/true);
  EXPECT_EQ(0, read_requests_);
  requester_->GetBuffer(base::DoNothing());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, read_requests_);
}

TEST_F(ReceiverSessionImplTest, SwitchToRemotingWithSameConfig) {
  StartStream(/*is_remoting=*/false);
  StartStream(/*is_remoting=*/true);
  EXPECT_EQ(0, read_requests_);
  ExpectNewPipe();
  requester_->GetBuffer(base::DoNothing());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, read_requests_);
}

TEST_F(ReceiverSessionImplTest, SwitchToMirroringWithSameConfig) {
  StartStream(/*is_remoting=*/true);
  read_requests_ = 0;
  StartStream(/*is_remoting=*/false);
  ExpectNewPipe();
  EXPECT_EQ(0, read_requests_);
}

TEST_F(ReceiverSessionImplTest,
       SwitchToRemotingReplaysEnableBitstreamConverter) {
  StartStream(/*is_remoting=*/false);
  base::test::TestFuture<bool> enable_result;
  requester_->EnableBitstreamConverter(enable_result.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(enable_result.Get());
  EXPECT_EQ(0, bitstream_converter_calls_);

  defer_bitstream_converter_ = true;
  StartStream(/*is_remoting=*/true);
  EXPECT_EQ(1, bitstream_converter_calls_);
  ASSERT_TRUE(pending_bitstream_converter_cb_);

  ExpectNewPipe();
  requester_->GetBuffer(base::DoNothing());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(0, read_requests_);

  std::move(pending_bitstream_converter_cb_).Run(true);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, read_requests_);
}

}  // namespace
}  // namespace cast_streaming
