// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/mojo/services/mojo_audio_decoder_service.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/task_environment.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/channel_layout.h"
#include "media/base/media_log.h"
#include "media/base/media_util.h"
#include "media/base/mock_filters.h"
#include "media/mojo/mojom/audio_decoder.mojom.h"
#include "media/mojo/services/mojo_cdm_service_context.h"
#include "media/mojo/services/mojo_media_client.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_associated_receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/functions.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::test::RunOnceCallback;
using testing::_;
using testing::StrictMock;

namespace media {

namespace {

class MockAudioDecoderClient : public mojom::AudioDecoderClient {
 public:
  MockAudioDecoderClient() = default;
  ~MockAudioDecoderClient() override = default;

  MOCK_METHOD(void, OnBufferDecoded, (mojom::AudioBufferPtr), (override));
  MOCK_METHOD(void, OnWaiting, (WaitingReason), (override));
};

class TestMockAudioDecoder : public MockAudioDecoder {
 public:
  TestMockAudioDecoder() = default;
  ~TestMockAudioDecoder() override = default;

  base::WeakPtr<TestMockAudioDecoder> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestMockAudioDecoder> weak_factory_{this};
};

using CreateAudioDecoderCB =
    base::RepeatingCallback<std::unique_ptr<AudioDecoder>()>;

class TestMojoMediaClient : public MojoMediaClient {
 public:
  explicit TestMojoMediaClient(CreateAudioDecoderCB create_audio_decoder_cb)
      : create_audio_decoder_cb_(std::move(create_audio_decoder_cb)) {}

  std::unique_ptr<AudioDecoder> CreateAudioDecoder(
      scoped_refptr<base::SequencedTaskRunner> task_runner,
      std::unique_ptr<MediaLog> media_log) override {
    return create_audio_decoder_cb_.Run();
  }

 private:
  CreateAudioDecoderCB create_audio_decoder_cb_;
};

}  // namespace

class MojoAudioDecoderServiceTest : public testing::Test {
 public:
  MojoAudioDecoderServiceTest()
      : mojo_media_client_(base::BindRepeating(
            &MojoAudioDecoderServiceTest::CreateAudioDecoder,
            base::Unretained(this))) {
    service_ = std::make_unique<MojoAudioDecoderService>(
        &mojo_media_client_, &mojo_cdm_service_context_,
        task_environment_.GetMainThreadTaskRunner());

    receiver_ = std::make_unique<mojo::Receiver<mojom::AudioDecoder>>(
        service_.get(), remote_service_.BindNewPipeAndPassReceiver());
  }

  ~MojoAudioDecoderServiceTest() override {
    if (client_receiver_) {
      client_receiver_->Close();
    }
  }

  std::unique_ptr<AudioDecoder> CreateAudioDecoder() {
    if (should_create_decoder_fail_) {
      return nullptr;
    }
    auto decoder = std::make_unique<StrictMock<TestMockAudioDecoder>>();
    mock_audio_decoder_ = decoder->GetWeakPtr();
    return decoder;
  }

  void OnProcessError(const std::string& error) {
    bad_message_called_ = true;
    if (bad_message_quit_closure_) {
      std::move(bad_message_quit_closure_).Run();
    }
  }

  void ConstructService() {
    mojo::PendingAssociatedRemote<mojom::AudioDecoderClient> client_remote;
    client_receiver_ = mojo::MakeSelfOwnedAssociatedReceiver(
        std::make_unique<MockAudioDecoderClient>(),
        client_remote.InitWithNewEndpointAndPassReceiver());

    mojo::PendingRemote<mojom::MediaLog> media_log_remote;
    std::ignore = media_log_remote.InitWithNewPipeAndPassReceiver();

    remote_service_->Construct(std::move(client_remote),
                               std::move(media_log_remote));
    remote_service_.FlushForTesting();
  }

  bool WaitForBadMessage() {
    if (bad_message_called_) {
      return true;
    }
    base::RunLoop run_loop;
    bad_message_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    return bad_message_called_;
  }

  void InitializeService(const AudioDecoderConfig& config,
                         bool expected_success = true) {
    base::RunLoop run_loop;
    remote_service_->Initialize(
        config, std::nullopt,
        base::BindOnce(
            [](base::OnceClosure quit_closure, bool expected_success,
               const DecoderStatus& status, bool needs_bitstream_conversion,
               AudioDecoderType decoder_type) {
              EXPECT_EQ(status.is_ok(), expected_success);
              std::move(quit_closure).Run();
            },
            run_loop.QuitClosure(), expected_success));
    run_loop.Run();
  }

  void SetDataSource() {
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer, consumer),
              MOJO_RESULT_OK);
    remote_service_->SetDataSource(std::move(consumer));
    remote_service_.FlushForTesting();
  }

  AudioDecoderConfig GetTestConfig() {
    return AudioDecoderConfig(AudioCodec::kVorbis, kSampleFormatPlanarF32,
                              ChannelLayoutConfig::Stereo(), 44100,
                              std::vector<uint8_t>(),
                              EncryptionScheme::kUnencrypted);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  MojoCdmServiceContext mojo_cdm_service_context_;
  TestMojoMediaClient mojo_media_client_;
  std::unique_ptr<MojoAudioDecoderService> service_;
  std::unique_ptr<mojo::Receiver<mojom::AudioDecoder>> receiver_;
  mojo::Remote<mojom::AudioDecoder> remote_service_;

  base::WeakPtr<TestMockAudioDecoder> mock_audio_decoder_;
  bool should_create_decoder_fail_ = false;

  mojo::SelfOwnedAssociatedReceiverRef<mojom::AudioDecoderClient>
      client_receiver_;

  bool bad_message_called_ = false;
  base::OnceClosure bad_message_quit_closure_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting process_error_handler_{
      base::BindRepeating(&MojoAudioDecoderServiceTest::OnProcessError,
                          base::Unretained(this))};
};

TEST_F(MojoAudioDecoderServiceTest, Construct_Success) {
  ConstructService();
  EXPECT_FALSE(bad_message_called_);
  EXPECT_NE(mock_audio_decoder_, nullptr);
}

TEST_F(MojoAudioDecoderServiceTest, Construct_Duplicate) {
  ConstructService();
  EXPECT_FALSE(bad_message_called_);

  // Call Construct again manually to avoid overwriting client_receiver_
  // and causing a leak.
  mojo::PendingAssociatedRemote<mojom::AudioDecoderClient> client_remote2;
  auto client_receiver2 = mojo::MakeSelfOwnedAssociatedReceiver(
      std::make_unique<MockAudioDecoderClient>(),
      client_remote2.InitWithNewEndpointAndPassReceiver());

  mojo::PendingRemote<mojom::MediaLog> media_log_remote2;
  std::ignore = media_log_remote2.InitWithNewPipeAndPassReceiver();

  remote_service_->Construct(std::move(client_remote2),
                             std::move(media_log_remote2));
  remote_service_.FlushForTesting();

  ASSERT_TRUE(WaitForBadMessage());

  if (client_receiver2) {
    client_receiver2->Close();
  }
}

TEST_F(MojoAudioDecoderServiceTest, Initialize_BeforeConstruct) {
  // Call Initialize before Construct.
  InitializeService(GetTestConfig(), /*expected_success=*/false);
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, SetDataSource_Duplicate) {
  ConstructService();
  SetDataSource();
  EXPECT_FALSE(bad_message_called_);

  // Call SetDataSource again.
  SetDataSource();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Initialize_Success) {
  ConstructService();
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(RunOnceCallback<2>(DecoderStatus::Codes::kOk));
  InitializeService(GetTestConfig(), /*expected_success=*/true);
  EXPECT_FALSE(bad_message_called_);
}

TEST_F(MojoAudioDecoderServiceTest, Initialize_Failure_ResetsDecoder) {
  ConstructService();
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(
          RunOnceCallback<2>(DecoderStatus::Codes::kFailedToCreateDecoder));
  InitializeService(GetTestConfig(), /*expected_success=*/false);
  EXPECT_FALSE(bad_message_called_);

  // Subsequent Initialize should fail with bad message because decoder_ was
  // reset.
  InitializeService(GetTestConfig(), /*expected_success=*/false);
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Decode_BeforeConstruct) {
  base::RunLoop run_loop;
  remote_service_->Decode(
      mojom::DecoderBuffer::NewEos(mojom::EosDecoderBuffer::New()),
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status) {
            EXPECT_FALSE(status.is_ok());
            std::move(quit_closure).Run();
          },
          run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Reset_BeforeConstruct) {
  base::RunLoop run_loop;
  remote_service_->Reset(base::BindOnce(
      [](base::OnceClosure quit_closure) { std::move(quit_closure).Run(); },
      run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Decode_BeforeSetDataSource) {
  ConstructService();
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(RunOnceCallback<2>(DecoderStatus::Codes::kOk));
  InitializeService(GetTestConfig(), /*expected_success=*/true);
  EXPECT_FALSE(bad_message_called_);

  base::RunLoop run_loop;
  remote_service_->Decode(
      mojom::DecoderBuffer::NewEos(mojom::EosDecoderBuffer::New()),
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status) {
            EXPECT_FALSE(status.is_ok());
            std::move(quit_closure).Run();
          },
          run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Reset_BeforeSetDataSource) {
  ConstructService();
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(RunOnceCallback<2>(DecoderStatus::Codes::kOk));
  InitializeService(GetTestConfig(), /*expected_success=*/true);
  EXPECT_FALSE(bad_message_called_);

  base::RunLoop run_loop;
  remote_service_->Reset(base::BindOnce(
      [](base::OnceClosure quit_closure) { std::move(quit_closure).Run(); },
      run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Initialize_Overlapping) {
  ConstructService();
  AudioDecoder::InitCB pending_init_cb;
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(
          [&](const AudioDecoderConfig&, CdmContext*,
              AudioDecoder::InitCB& init_cb, const AudioDecoder::OutputCB&,
              const WaitingCB&) { pending_init_cb = std::move(init_cb); });

  bool init1_called = false;
  base::RunLoop init1_loop;
  remote_service_->Initialize(
      GetTestConfig(), std::nullopt,
      base::BindOnce(
          [](bool* called, base::OnceClosure quit_closure, const DecoderStatus&,
             bool, AudioDecoderType) {
            *called = true;
            std::move(quit_closure).Run();
          },
          &init1_called, init1_loop.QuitClosure()));

  base::RunLoop init2_loop;
  remote_service_->Initialize(
      GetTestConfig(), std::nullopt,
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status, bool,
             AudioDecoderType) {
            EXPECT_FALSE(status.is_ok());
            std::move(quit_closure).Run();
          },
          init2_loop.QuitClosure()));
  init2_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
  EXPECT_FALSE(init1_called);
  ASSERT_TRUE(pending_init_cb);

  // Completing the first Initialize after the bad message must not crash.
  std::move(pending_init_cb).Run(DecoderStatus::Codes::kOk);
  init1_loop.Run();
  EXPECT_TRUE(init1_called);
}

TEST_F(MojoAudioDecoderServiceTest, Decode_BeforeInitialize) {
  ConstructService();
  SetDataSource();

  base::RunLoop run_loop;
  remote_service_->Decode(
      mojom::DecoderBuffer::NewEos(mojom::EosDecoderBuffer::New()),
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status) {
            EXPECT_FALSE(status.is_ok());
            std::move(quit_closure).Run();
          },
          run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Reset_BeforeInitialize) {
  ConstructService();
  SetDataSource();

  base::RunLoop run_loop;
  remote_service_->Reset(base::BindOnce(
      [](base::OnceClosure quit_closure) { std::move(quit_closure).Run(); },
      run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());
}

TEST_F(MojoAudioDecoderServiceTest, Decode_WhileInitializing) {
  ConstructService();
  SetDataSource();

  AudioDecoder::InitCB pending_init_cb;
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(
          [&](const AudioDecoderConfig&, CdmContext*,
              AudioDecoder::InitCB& init_cb, const AudioDecoder::OutputCB&,
              const WaitingCB&) { pending_init_cb = std::move(init_cb); });

  base::RunLoop init_loop;
  remote_service_->Initialize(
      GetTestConfig(), std::nullopt,
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status, bool,
             AudioDecoderType) {
            EXPECT_TRUE(status.is_ok());
            std::move(quit_closure).Run();
          },
          init_loop.QuitClosure()));

  base::RunLoop decode_loop;
  remote_service_->Decode(
      mojom::DecoderBuffer::NewEos(mojom::EosDecoderBuffer::New()),
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status) {
            EXPECT_FALSE(status.is_ok());
            std::move(quit_closure).Run();
          },
          decode_loop.QuitClosure()));
  decode_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());

  bad_message_called_ = false;
  base::RunLoop reset_loop;
  remote_service_->Reset(base::BindOnce(
      [](base::OnceClosure quit_closure) { std::move(quit_closure).Run(); },
      reset_loop.QuitClosure()));
  reset_loop.Run();
  ASSERT_TRUE(WaitForBadMessage());

  ASSERT_TRUE(pending_init_cb);
  std::move(pending_init_cb).Run(DecoderStatus::Codes::kOk);
  init_loop.Run();
}

TEST_F(MojoAudioDecoderServiceTest, PendingReadSurvivesReinitFailure) {
  ConstructService();
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(RunOnceCallback<2>(DecoderStatus::Codes::kOk));
  InitializeService(GetTestConfig(), /*expected_success=*/true);

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer, consumer), MOJO_RESULT_OK);
  remote_service_->SetDataSource(std::move(consumer));
  remote_service_.FlushForTesting();

  // Queue a Decode whose payload is not yet written to the data pipe.
  auto data_buffer = mojom::DataDecoderBuffer::New();
  data_buffer->data_size = 4;
  base::RunLoop decode_loop;
  remote_service_->Decode(
      mojom::DecoderBuffer::NewData(std::move(data_buffer)),
      base::BindOnce(
          [](base::OnceClosure quit_closure, const DecoderStatus& status) {
            EXPECT_FALSE(status.is_ok());
            std::move(quit_closure).Run();
          },
          decode_loop.QuitClosure()));
  remote_service_.FlushForTesting();

  // Fail a subsequent re-Initialize so decoder_ is reset while the read is
  // still pending.
  EXPECT_CALL(*mock_audio_decoder_, Initialize_(_, _, _, _, _))
      .WillOnce(
          RunOnceCallback<2>(DecoderStatus::Codes::kFailedToCreateDecoder));
  InitializeService(GetTestConfig(), /*expected_success=*/false);
  EXPECT_EQ(mock_audio_decoder_, nullptr);

  // Completing the data pipe read must return failure without dereferencing
  // the reset decoder_.
  static constexpr uint8_t kPayload[4] = {1, 2, 3, 4};
  size_t actually_written = 0;
  ASSERT_EQ(producer->WriteData(kPayload, MOJO_WRITE_DATA_FLAG_NONE,
                                actually_written),
            MOJO_RESULT_OK);
  ASSERT_EQ(actually_written, 4u);
  decode_loop.Run();
}

}  // namespace media
