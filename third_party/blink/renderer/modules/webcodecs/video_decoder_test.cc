// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webcodecs/video_decoder.h"

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "media/base/decoder_buffer.h"
#include "media/base/mock_filters.h"
#include "media/base/video_frame.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_encoded_video_chunk.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_encoded_video_chunk_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_encoded_video_chunk_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_decoder_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_decoder_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_decoder_support.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_frame.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/mock_function_scope.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/modules/webcodecs/codec_pressure_manager.h"
#include "third_party/blink/renderer/modules/webcodecs/codec_pressure_manager_provider.h"
#include "third_party/blink/renderer/modules/webcodecs/encoded_video_chunk.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame.h"
#include "third_party/blink/renderer/platform/scheduler/public/page_scheduler.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

namespace {

using testing::_;
using testing::Unused;

class MockErrorCallbackFunction : public ScriptFunction {
 public:
  explicit MockErrorCallbackFunction(v8::Isolate* isolate)
      : isolate_(isolate) {}

  MOCK_METHOD1(OnError, void(const String&));

  ScriptValue Call(ScriptState* script_state, ScriptValue args) override {
    OnError(V8DOMException::ToWrappable(isolate_, args.V8Value())->name());
    return ScriptValue();
  }

 private:
  raw_ptr<v8::Isolate> const isolate_;
};

class MockVideoFrameOutputCallbackFunction : public ScriptFunction {
 public:
  MOCK_METHOD1(OnOutput, void(int64_t));

  ScriptValue Call(ScriptState* script_state, ScriptValue args) override {
    auto* frame =
        V8VideoFrame::ToWrappable(script_state->GetIsolate(), args.V8Value());
    EXPECT_TRUE(frame);
    if (frame) {
      OnOutput(frame->timestamp());
      frame->close();
    }
    return ScriptValue();
  }
};

class DestructionTrackingMockVideoDecoder : public media::MockVideoDecoder {
 public:
  DestructionTrackingMockVideoDecoder(bool is_platform_decoder,
                                      base::OnceClosure on_destroyed)
      : media::MockVideoDecoder(is_platform_decoder,
                                /*supports_decryption=*/false,
                                /*decoder_id=*/1),
        on_destroyed_(std::move(on_destroyed)) {}
  ~DestructionTrackingMockVideoDecoder() override {
    if (on_destroyed_) {
      std::move(on_destroyed_).Run();
    }
  }

 private:
  base::OnceClosure on_destroyed_;
};

class FakeVideoDecoder : public VideoDecoder {
 public:
  FakeVideoDecoder(ScriptState* script_state,
                   const VideoDecoderInit* init,
                   ExceptionState& exception_state)
      : VideoDecoder(script_state, init, exception_state) {}
  ~FakeVideoDecoder() override = default;

  using VideoDecoder::MakeInput;
  using VideoDecoder::MakeOutput;
  using VideoDecoder::OnReset;

  void SetupMockHardwareDecoder(base::RepeatingClosure quit_closure) {
    SetDecoderForTesting(std::make_unique<media::MockVideoDecoder>(
        /*is_platform_decoder=*/true, /*supports_decription=*/false,
        /*decoder_id=*/1));
    SetupExpectations(std::move(quit_closure));
  }

  void SetupMockSoftwareDecoder(base::RepeatingClosure quit_closure) {
    CreateMockSoftwareDecoder();
    SetupExpectations(std::move(quit_closure));
  }

  void CreateMockSoftwareDecoder() {
    SetDecoderForTesting(std::make_unique<media::MockVideoDecoder>(
        /*is_platform_decoder=*/false, /*supports_decription=*/false,
        /*decoder_id=*/2));
  }

  void SetupTrackingHardwareDecoder(base::OnceClosure on_destroyed,
                                    base::RepeatingClosure quit_closure) {
    SetDecoderForTesting(std::make_unique<DestructionTrackingMockVideoDecoder>(
        /*is_platform_decoder=*/true, std::move(on_destroyed)));
    SetupExpectations(std::move(quit_closure));
  }

  media::MockVideoDecoder* mock_decoder() {
    return static_cast<media::MockVideoDecoder*>(decoder());
  }

 private:
  void SetHardwarePreference(HardwarePreference preference) override {}

  void SetupExpectations(base::RepeatingClosure quit_closure) {
    EXPECT_CALL(*mock_decoder(), GetMaxDecodeRequests())
        .WillRepeatedly(testing::Return(4));

    // Due to how this test injects a mock decoder via SetDecoderForTesting(),
    // calls to configure() result in an EOS buffer being sent to the decoder.
    EXPECT_CALL(*mock_decoder(), Decode_(_, _))
        .WillOnce([](Unused, media::VideoDecoder::DecodeCB& decode_cb) {
          scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
              FROM_HERE,
              blink::BindOnce(std::move(decode_cb), media::OkStatus()));
        });

    EXPECT_CALL(*mock_decoder(), Initialize_(_, _, _, _, _, _))
        .WillOnce([quit_closure](Unused, Unused, Unused,
                                 media::VideoDecoder::InitCB& init_cb, Unused,
                                 Unused) {
          scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
              FROM_HERE,
              blink::BindOnce(std::move(init_cb), media::OkStatus()));
          scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
              FROM_HERE, std::move(quit_closure));
        });
  }
};

class VideoDecoderTest : public testing::Test {
 public:
  VideoDecoderTest() = default;
  ~VideoDecoderTest() override = default;

  FakeVideoDecoder* CreateFakeDecoder(ScriptState* script_state,
                                      VideoDecoderInit* init,
                                      ExceptionState& exception_state) {
    return MakeGarbageCollected<FakeVideoDecoder>(script_state, init,
                                                  exception_state);
  }

  VideoDecoderInit* CreateVideoDecoderInit(ScriptState* script_state,
                                           MockFunctionScope& mock_functions) {
    auto* init = MakeGarbageCollected<VideoDecoderInit>();
    init->setOutput(V8VideoFrameOutputCallback::Create(
        mock_functions.ExpectNoCall()->ToV8Function(script_state)));
    init->setError(V8WebCodecsErrorCallback::Create(
        mock_functions.ExpectNoCall()->ToV8Function(script_state)));
    return init;
  }

  VideoDecoderConfig* CreateVideoConfig() {
    auto* config = MakeGarbageCollected<VideoDecoderConfig>();
    config->setCodec("vp09.00.10.08");
    return config;
  }

  VideoDecoderSupport* ToVideoDecoderSupport(V8TestingScope* v8_scope,
                                             ScriptValue value) {
    return NativeValueTraits<VideoDecoderSupport>::NativeValue(
        v8_scope->GetIsolate(), value.V8Value(), v8_scope->GetExceptionState());
  }

  void ExpectPromiseRejectedWithAbortError(
      V8TestingScope& v8_scope,
      ScriptPromise<IDLUndefined> promise) {
    ScriptPromiseTester tester(v8_scope.GetScriptState(), promise);
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsRejected());
    auto* exception = V8DOMException::ToWrappable(v8_scope.GetIsolate(),
                                                  tester.Value().V8Value());
    ASSERT_TRUE(exception);
    EXPECT_EQ(exception->name(),
              DOMException::GetErrorName(DOMExceptionCode::kAbortError));
  }

  media::VideoDecoder::InitCB ConfigureWithPendingInit(
      V8TestingScope& v8_scope,
      FakeVideoDecoder* fake_decoder,
      VideoDecoderConfig* config) {
    fake_decoder->CreateMockSoftwareDecoder();
    EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
        .WillRepeatedly(testing::Return(4));
    EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
        .WillOnce([](Unused, media::VideoDecoder::DecodeCB& decode_cb) {
          std::move(decode_cb).Run(media::OkStatus());
        });
    base::test::TestFuture<media::VideoDecoder::InitCB> init_cb_future;
    EXPECT_CALL(*fake_decoder->mock_decoder(), Initialize_(_, _, _, _, _, _))
        .WillOnce([&init_cb_future](Unused, Unused, Unused,
                                    media::VideoDecoder::InitCB& init_cb,
                                    Unused, Unused) {
          init_cb_future.SetValue(std::move(init_cb));
        });

    fake_decoder->configure(config, v8_scope.GetExceptionState());
    EXPECT_FALSE(v8_scope.GetExceptionState().HadException());
    return init_cb_future.Take();
  }

  media::VideoDecoder::DecodeCB ConfigureUnsupportedWithPendingFlush(
      V8TestingScope& v8_scope,
      FakeVideoDecoder* fake_decoder) {
    media::VideoDecoder::DecodeCB pending_eos_cb;
    EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
        .WillRepeatedly(testing::Return(4));
    EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
        .WillOnce([&pending_eos_cb](scoped_refptr<media::DecoderBuffer> buffer,
                                    media::VideoDecoder::DecodeCB& decode_cb) {
          EXPECT_TRUE(buffer->end_of_stream());
          EXPECT_FALSE(buffer->next_config().has_value());
          pending_eos_cb = std::move(decode_cb);
        });

    auto* unsupported_config = MakeGarbageCollected<VideoDecoderConfig>();
    unsupported_config->setCodec("unsupported");
    fake_decoder->configure(unsupported_config, v8_scope.GetExceptionState());
    EXPECT_FALSE(v8_scope.GetExceptionState().HadException());
    return pending_eos_cb;
  }

  test::TaskEnvironment task_environment_;
};

TEST_F(VideoDecoderTest, HardwareDecodersApplyPressure) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto& pressure_manager_provider =
      CodecPressureManagerProvider::From(*v8_scope.GetExecutionContext());

  auto* decoder_pressure_manager =
      pressure_manager_provider.GetDecoderPressureManager();
  auto* encoder_pressure_manager =
      pressure_manager_provider.GetEncoderPressureManager();

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());

  ASSERT_TRUE(fake_decoder);
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  ASSERT_FALSE(fake_decoder->is_applying_codec_pressure());
  ASSERT_EQ(0u, decoder_pressure_manager->pressure_for_testing());
  ASSERT_EQ(0u, encoder_pressure_manager->pressure_for_testing());

  {
    base::RunLoop run_loop;
    fake_decoder->SetupMockHardwareDecoder(run_loop.QuitClosure());

    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // Make sure VideoDecoders apply pressure when configured with a HW decoder.
  ASSERT_TRUE(fake_decoder->is_applying_codec_pressure());
  ASSERT_EQ(1u, decoder_pressure_manager->pressure_for_testing());
  ASSERT_EQ(0u, encoder_pressure_manager->pressure_for_testing());

  {
    base::RunLoop run_loop;
    fake_decoder->SetupMockSoftwareDecoder(run_loop.QuitClosure());

    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // Make sure the pressure is released when reconfigured with a SW decoder.
  ASSERT_FALSE(fake_decoder->is_applying_codec_pressure());
  ASSERT_EQ(0u, decoder_pressure_manager->pressure_for_testing());
  ASSERT_EQ(0u, encoder_pressure_manager->pressure_for_testing());
}

TEST_F(VideoDecoderTest, ResetReleasesPressure) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());

  ASSERT_TRUE(fake_decoder);
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  // Create a HW decoder.
  {
    base::RunLoop run_loop;
    fake_decoder->SetupMockHardwareDecoder(run_loop.QuitClosure());

    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // Make sure VideoDecoders apply pressure when configured with a HW decoder.
  ASSERT_TRUE(fake_decoder->is_applying_codec_pressure());

  // Satisfy reclamation preconditions.
  fake_decoder->SimulateLifecycleStateForTesting(
      scheduler::SchedulingLifecycleState::kHidden);
  fake_decoder->SetGlobalPressureExceededFlag(true);

  // The reclamation timer should be running.
  EXPECT_TRUE(fake_decoder->IsReclamationTimerActiveForTesting());

  // Reset the codec.
  EXPECT_CALL(*fake_decoder->mock_decoder(), Reset_(_))
      .WillOnce([](base::OnceClosure& closure) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, std::move(closure));
      });
  fake_decoder->reset(v8_scope.GetExceptionState());

  // The underlying codec might not be internally released.
  ASSERT_TRUE(fake_decoder->is_applying_codec_pressure());
  EXPECT_TRUE(fake_decoder->IsReclamationTimerActiveForTesting());

  // Reclaiming the codec after a period of inactivity should release pressure.
  fake_decoder->SimulateCodecReclaimedForTesting();
  ASSERT_FALSE(fake_decoder->is_applying_codec_pressure());
  EXPECT_FALSE(fake_decoder->IsReclamationTimerActiveForTesting());
}

TEST_F(VideoDecoderTest, isConfigureSupportedWithInvalidSWConfig) {
  V8TestingScope v8_scope;

  auto* config = MakeGarbageCollected<VideoDecoderConfig>();
  config->setCodec("invalid video codec");
  config->setHardwareAcceleration(V8HardwarePreference::Enum::kPreferSoftware);
  auto promise = VideoDecoder::isConfigSupported(
      v8_scope.GetScriptState(), config, v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  ScriptPromiseTester tester(v8_scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  auto* result = ToVideoDecoderSupport(&v8_scope, tester.Value());
  EXPECT_FALSE(result->supported());
}

TEST_F(VideoDecoderTest, isConfigureSupportedWithInvalidHWConfig) {
  V8TestingScope v8_scope;

  auto* config = MakeGarbageCollected<VideoDecoderConfig>();
  config->setCodec("invalid video codec");
  config->setHardwareAcceleration(V8HardwarePreference::Enum::kPreferHardware);
  auto promise = VideoDecoder::isConfigSupported(
      v8_scope.GetScriptState(), config, v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  ScriptPromiseTester tester(v8_scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  auto* result = ToVideoDecoderSupport(&v8_scope, tester.Value());
  EXPECT_FALSE(result->supported());
}

TEST_F(VideoDecoderTest, ConfigureGeneratesConfigChangeEOS) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());

  fake_decoder->CreateMockSoftwareDecoder();

  base::RunLoop run_loop;
  EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
      .WillRepeatedly(testing::Return(4));

  // Due to how this test overrides decoder(), calls to configure() result in
  // an EOS buffer being sent to the decoder.
  EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
      .WillOnce([](scoped_refptr<media::DecoderBuffer> buffer,
                   media::VideoDecoder::DecodeCB& decode_cb) {
        EXPECT_TRUE(buffer->end_of_stream());
        EXPECT_TRUE(buffer->next_config().has_value());

        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE,
            blink::BindOnce(std::move(decode_cb), media::OkStatus()));
      });

  EXPECT_CALL(*fake_decoder->mock_decoder(), Initialize_(_, _, _, _, _, _))
      .WillOnce([&](Unused, Unused, Unused,
                    media::VideoDecoder::InitCB& init_cb, Unused, Unused) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, blink::BindOnce(std::move(init_cb), media::OkStatus()));
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
      });

  fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  run_loop.Run();
}

TEST_F(VideoDecoderTest, TooManyDecodersGeneratesQuotaExceededError) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* init = MakeGarbageCollected<VideoDecoderInit>();
  init->setOutput(V8VideoFrameOutputCallback::Create(
      mock_functions.ExpectNoCall()->ToV8Function(v8_scope.GetScriptState())));

  auto* error_callback = MakeGarbageCollected<MockErrorCallbackFunction>(
      v8_scope.GetScriptState()->GetIsolate());
  EXPECT_CALL(*error_callback, OnError(DOMException::GetErrorName(
                                   DOMExceptionCode::kQuotaExceededError)))
      .Times(1);
  init->setError(V8WebCodecsErrorCallback::Create(
      error_callback->ToV8Function(v8_scope.GetScriptState())));

  auto* fake_decoder = CreateFakeDecoder(v8_scope.GetScriptState(), init,
                                         v8_scope.GetExceptionState());

  fake_decoder->CreateMockSoftwareDecoder();

  base::RunLoop run_loop;
  EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
      .WillRepeatedly(testing::Return(4));

  // Due to how this test overrides decoder(), calls to configure() result in
  // an EOS buffer being sent to the decoder.
  EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
      .WillOnce([](scoped_refptr<media::DecoderBuffer> buffer,
                   media::VideoDecoder::DecodeCB& decode_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE,
            blink::BindOnce(std::move(decode_cb), media::OkStatus()));
      });

  EXPECT_CALL(*fake_decoder->mock_decoder(), Initialize_(_, _, _, _, _, _))
      .WillOnce([&](Unused, Unused, Unused,
                    media::VideoDecoder::InitCB& init_cb, Unused, Unused) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE,
            blink::BindOnce(std::move(init_cb),
                            media::DecoderStatus::Codes::kTooManyDecoders));
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
      });

  fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  run_loop.Run();
}

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
TEST_F(VideoDecoderTest, BitstreamConversionPreservesKeyFrameFlag) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());

  constexpr auto kAvcc = std::to_array<uint8_t>(
      {0x01, 0x42, 0x00, 0x28, 0xFF, 0xE1, 0x00, 0x08, 0x67, 0x42, 0x00, 0x28,
       0xE9, 0x05, 0x89, 0xC8, 0x01, 0x00, 0x04, 0x68, 0xCE, 0x06, 0xF2, 0x00});

  auto* config = MakeGarbageCollected<VideoDecoderConfig>();
  config->setCodec("avc1.420028");
  config->setHardwareAcceleration(V8HardwarePreference::Enum::kPreferSoftware);
  config->setDescription(MakeGarbageCollected<AllowSharedBufferSource>(
      DOMArrayBuffer::Create(kAvcc)));

  {
    base::RunLoop run_loop;
    fake_decoder->SetupMockSoftwareDecoder(run_loop.QuitWhenIdleClosure());
    fake_decoder->configure(config, v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  constexpr auto kH264KeyFrame = std::to_array<uint8_t>(
      {0x00, 0x00, 0x00, 0x08, 0x65, 0xB8, 0x40, 0x57, 0x0B, 0xF0, 0xDF, 0xF8});

  auto* chunk_init = MakeGarbageCollected<EncodedVideoChunkInit>();
  chunk_init->setType(V8EncodedVideoChunkType::Enum::kKey);
  chunk_init->setTimestamp(0);
  chunk_init->setData(MakeGarbageCollected<AllowSharedBufferSource>(
      DOMArrayBuffer::Create(kH264KeyFrame)));
  auto* chunk = EncodedVideoChunk::Create(v8_scope.GetScriptState(), chunk_init,
                                          v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  {
    base::RunLoop run_loop;
    EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
        .WillOnce([&run_loop](scoped_refptr<media::DecoderBuffer> buffer,
                              media::VideoDecoder::DecodeCB& decode_cb) {
          EXPECT_TRUE(buffer->is_key_frame());
          scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
              FROM_HERE,
              blink::BindOnce(std::move(decode_cb), media::OkStatus()));
          run_loop.Quit();
        });

    fake_decoder->decode(chunk, v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    run_loop.Run();
  }
}
#endif

EncodedVideoChunk* CreateChunkWithDuration(
    int64_t timestamp_us,
    std::optional<int64_t> duration_us = std::nullopt) {
  auto buffer = base::MakeRefCounted<media::DecoderBuffer>(0);
  buffer->set_timestamp(base::Microseconds(timestamp_us));
  buffer->set_duration(duration_us ? base::Microseconds(*duration_us)
                                   : media::kNoTimestamp);
  buffer->set_is_key_frame(true);
  return MakeGarbageCollected<EncodedVideoChunk>(std::move(buffer));
}

scoped_refptr<media::VideoFrame> CreateMediaFrameWithTimestamp(
    int64_t timestamp_us) {
  auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(16, 16));
  frame->set_timestamp(base::Microseconds(timestamp_us));
  return frame;
}

TEST_F(VideoDecoderTest, OutputDurationWithDuplicateTimestamps) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  auto* chunk1 =
      CreateChunkWithDuration(/*timestamp_us=*/0, /*duration_us=*/111);
  auto* chunk2 =
      CreateChunkWithDuration(/*timestamp_us=*/0, /*duration_us=*/222);

  ASSERT_TRUE(
      fake_decoder->MakeInput(*chunk1, /*verify_key_frame=*/false).has_value());
  ASSERT_TRUE(
      fake_decoder->MakeInput(*chunk2, /*verify_key_frame=*/false).has_value());

  auto out1 = fake_decoder->MakeOutput(CreateMediaFrameWithTimestamp(0),
                                       v8_scope.GetExecutionContext());
  ASSERT_TRUE(out1.has_value());
  EXPECT_EQ(std::optional<uint64_t>(111u), std::move(out1).value()->duration());

  auto out2 = fake_decoder->MakeOutput(CreateMediaFrameWithTimestamp(0),
                                       v8_scope.GetExecutionContext());
  ASSERT_TRUE(out2.has_value());
  EXPECT_EQ(std::optional<uint64_t>(222u), std::move(out2).value()->duration());

  // Both entries for timestamp 0 have been consumed.
  auto out3 = fake_decoder->MakeOutput(CreateMediaFrameWithTimestamp(0),
                                       v8_scope.GetExecutionContext());
  ASSERT_TRUE(out3.has_value());
  EXPECT_EQ(std::nullopt, std::move(out3).value()->duration());
}

TEST_F(VideoDecoderTest, OutputDurationWithReorderedTimestamps) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  // Enqueue 8 chunks with decode-order timestamps and distinct durations.
  for (int64_t i = 0; i < 8; ++i) {
    auto* chunk = CreateChunkWithDuration(/*timestamp_us=*/i * 1000,
                                          /*duration_us=*/5000 + i);
    ASSERT_TRUE(fake_decoder->MakeInput(*chunk, /*verify_key_frame=*/false)
                    .has_value());
  }

  // Emit outputs in B-frame reordered presentation sequence.
  constexpr std::array<int64_t, 8> kOutputOrder = {0, 2, 1, 4, 3, 6, 5, 7};
  for (int64_t idx : kOutputOrder) {
    auto out =
        fake_decoder->MakeOutput(CreateMediaFrameWithTimestamp(idx * 1000),
                                 v8_scope.GetExecutionContext());
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(std::optional<uint64_t>(5000u + idx),
              std::move(out).value()->duration());
  }
}

TEST_F(VideoDecoderTest, ResetClearsPendingChunkMetadata) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  {
    base::RunLoop run_loop;
    fake_decoder->SetupMockSoftwareDecoder(run_loop.QuitClosure());
    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  auto* pre_reset_chunk =
      CreateChunkWithDuration(/*timestamp_us=*/0, /*duration_us=*/111);
  ASSERT_TRUE(
      fake_decoder->MakeInput(*pre_reset_chunk, /*verify_key_frame=*/false)
          .has_value());

  EXPECT_CALL(*fake_decoder->mock_decoder(), Reset_(_))
      .WillOnce([](base::OnceClosure& closure) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, std::move(closure));
      });
  fake_decoder->reset(v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  auto* post_reset_chunk = CreateChunkWithDuration(/*timestamp_us=*/0);
  ASSERT_TRUE(
      fake_decoder->MakeInput(*post_reset_chunk, /*verify_key_frame=*/false)
          .has_value());

  auto out = fake_decoder->MakeOutput(CreateMediaFrameWithTimestamp(0),
                                      v8_scope.GetExecutionContext());
  ASSERT_TRUE(out.has_value());
  EXPECT_EQ(std::nullopt, std::move(out).value()->duration());
}

TEST_F(VideoDecoderTest, ResetDuringPostFlushInitialize) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  {
    base::test::TestFuture<void> init_done;
    fake_decoder->SetupMockSoftwareDecoder(init_done.GetRepeatingCallback());
    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    ASSERT_TRUE(init_done.Wait());
  }
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  // Trigger `flush()`; EOS succeeds and post-EOS `Initialize()` stays in
  // flight.
  media::VideoDecoder::InitCB pending_init_cb;
  EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
      .WillRepeatedly(testing::Return(4));
  EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
      .WillOnce([](scoped_refptr<media::DecoderBuffer> buffer,
                   media::VideoDecoder::DecodeCB& decode_cb) {
        EXPECT_TRUE(buffer->end_of_stream());
        std::move(decode_cb).Run(media::OkStatus());
      });
  EXPECT_CALL(*fake_decoder->mock_decoder(), Initialize_(_, _, _, _, _, _))
      .WillOnce(
          [&pending_init_cb](Unused, Unused, Unused,
                             media::VideoDecoder::InitCB& init_cb, Unused,
                             Unused) { pending_init_cb = std::move(init_cb); });

  auto flush_promise = fake_decoder->flush(v8_scope.GetScriptState(),
                                           v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  ASSERT_TRUE(pending_init_cb);
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  // Call `reset()` while post-EOS `Initialize()` is in flight.
  fake_decoder->reset(v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  EXPECT_EQ(fake_decoder->state(), V8CodecState::Enum::kUnconfigured);

  // Completing the aborted `Initialize()` must not resolve the aborted
  // `flush()` promise; the queued `kReset` discards the decoder instead of
  // calling `Reset()`.
  EXPECT_CALL(*fake_decoder->mock_decoder(), Reset_(_)).Times(0);
  std::move(pending_init_cb).Run(media::OkStatus());
  EXPECT_EQ(fake_decoder->mock_decoder(), nullptr);
  EXPECT_EQ(fake_decoder->state(), V8CodecState::Enum::kUnconfigured);

  ExpectPromiseRejectedWithAbortError(v8_scope, flush_promise);
  test::RunPendingTasks();
}

TEST_F(VideoDecoderTest, ResetDuringConfigureInitializeSuccess) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  auto* config = CreateVideoConfig();
  config->setRotation(90);
  media::VideoDecoder::InitCB pending_init_cb =
      ConfigureWithPendingInit(v8_scope, fake_decoder, config);
  ASSERT_TRUE(pending_init_cb);
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  fake_decoder->reset(v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  // Success of the aborted `configure()` must not apply `active_config_` or
  // `OnActiveConfigChanged()` (rotation 90), and the queued `kReset` discards
  // the decoder instead of calling `Reset()`.
  EXPECT_CALL(*fake_decoder->mock_decoder(), Reset_(_)).Times(0);
  std::move(pending_init_cb).Run(media::OkStatus());
  EXPECT_EQ(fake_decoder->mock_decoder(), nullptr);
  EXPECT_EQ(fake_decoder->state(), V8CodecState::Enum::kUnconfigured);

  auto out = fake_decoder->MakeOutput(CreateMediaFrameWithTimestamp(0),
                                      v8_scope.GetExecutionContext());
  ASSERT_TRUE(out.has_value());
  EXPECT_EQ(std::move(out).value()->rotation(), 0u);
  test::RunPendingTasks();
}

TEST_F(VideoDecoderTest, ResetDuringFlushError) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  {
    base::test::TestFuture<void> init_done;
    fake_decoder->SetupMockSoftwareDecoder(init_done.GetRepeatingCallback());
    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    ASSERT_TRUE(init_done.Wait());
  }
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  media::VideoDecoder::DecodeCB pending_eos_cb;
  EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
      .WillRepeatedly(testing::Return(4));
  EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
      .WillOnce([&pending_eos_cb](scoped_refptr<media::DecoderBuffer> buffer,
                                  media::VideoDecoder::DecodeCB& decode_cb) {
        EXPECT_TRUE(buffer->end_of_stream());
        pending_eos_cb = std::move(decode_cb);
      });

  auto flush_promise = fake_decoder->flush(v8_scope.GetScriptState(),
                                           v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  ASSERT_TRUE(pending_eos_cb);
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  fake_decoder->reset(v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  // Error from the pre-reset EOS must not close the decoder or fire
  // `error_cb_`; the queued `kReset` discards the errored decoder instead of
  // calling `Reset()`.
  EXPECT_CALL(*fake_decoder->mock_decoder(), Reset_(_)).Times(0);
  std::move(pending_eos_cb).Run(media::DecoderStatus::Codes::kFailed);
  EXPECT_EQ(fake_decoder->mock_decoder(), nullptr);
  EXPECT_EQ(fake_decoder->state(), V8CodecState::Enum::kUnconfigured);

  ExpectPromiseRejectedWithAbortError(v8_scope, flush_promise);
  test::RunPendingTasks();
}

TEST_F(VideoDecoderTest, UnsupportedConfigureFlushesPendingFramesBeforeError) {
  V8TestingScope v8_scope;

  auto* output_callback =
      MakeGarbageCollected<MockVideoFrameOutputCallbackFunction>();
  auto* error_callback = MakeGarbageCollected<MockErrorCallbackFunction>(
      v8_scope.GetScriptState()->GetIsolate());
  {
    testing::InSequence seq;
    EXPECT_CALL(*output_callback, OnOutput(42)).Times(1);
    EXPECT_CALL(*error_callback, OnError(DOMException::GetErrorName(
                                     DOMExceptionCode::kNotSupportedError)))
        .Times(1);
  }

  auto* init = MakeGarbageCollected<VideoDecoderInit>();
  init->setOutput(V8VideoFrameOutputCallback::Create(
      output_callback->ToV8Function(v8_scope.GetScriptState())));
  init->setError(V8WebCodecsErrorCallback::Create(
      error_callback->ToV8Function(v8_scope.GetScriptState())));

  auto* fake_decoder = CreateFakeDecoder(v8_scope.GetScriptState(), init,
                                         v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  // First configure succeeds and captures the media output callback.
  media::VideoDecoder::OutputCB media_output_cb;
  {
    base::test::TestFuture<void> init_done;
    fake_decoder->CreateMockSoftwareDecoder();
    EXPECT_CALL(*fake_decoder->mock_decoder(), GetMaxDecodeRequests())
        .WillRepeatedly(testing::Return(4));
    EXPECT_CALL(*fake_decoder->mock_decoder(), Decode_(_, _))
        .WillOnce([](Unused, media::VideoDecoder::DecodeCB& decode_cb) {
          std::move(decode_cb).Run(media::OkStatus());
        });
    EXPECT_CALL(*fake_decoder->mock_decoder(), Initialize_(_, _, _, _, _, _))
        .WillOnce([&](Unused, Unused, Unused,
                      media::VideoDecoder::InitCB& init_cb,
                      const media::VideoDecoder::OutputCB& output_cb, Unused) {
          media_output_cb = output_cb;
          std::move(init_cb).Run(media::OkStatus());
          init_done.GetRepeatingCallback().Run();
        });

    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    ASSERT_TRUE(init_done.Wait());
  }
  ASSERT_TRUE(media_output_cb);
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  // Reconfiguring with an unsupported codec must flush the active decoder with
  // a plain EOS buffer (no next_config) before reporting NotSupportedError.
  media::VideoDecoder::DecodeCB pending_eos_cb =
      ConfigureUnsupportedWithPendingFlush(v8_scope, fake_decoder);
  ASSERT_TRUE(pending_eos_cb);

  // Simulate a buffered frame being drained by EOS before EOS completes.
  media_output_cb.Run(CreateMediaFrameWithTimestamp(42));
  std::move(pending_eos_cb).Run(media::OkStatus());
  test::RunPendingTasks();

  EXPECT_EQ(fake_decoder->state(), V8CodecState::Enum::kClosed);
}

TEST_F(VideoDecoderTest, ResetDuringUnsupportedConfigureFlushSuppressesError) {
  V8TestingScope v8_scope;
  MockFunctionScope mock_functions(v8_scope.GetScriptState());

  auto* fake_decoder = CreateFakeDecoder(
      v8_scope.GetScriptState(),
      CreateVideoDecoderInit(v8_scope.GetScriptState(), mock_functions),
      v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  {
    base::test::TestFuture<void> init_done;
    fake_decoder->SetupMockSoftwareDecoder(init_done.GetRepeatingCallback());
    fake_decoder->configure(CreateVideoConfig(), v8_scope.GetExceptionState());
    ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
    ASSERT_TRUE(init_done.Wait());
  }
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  media::VideoDecoder::DecodeCB pending_eos_cb =
      ConfigureUnsupportedWithPendingFlush(v8_scope, fake_decoder);
  ASSERT_TRUE(pending_eos_cb);
  testing::Mock::VerifyAndClearExpectations(fake_decoder->mock_decoder());

  // Calling reset() while the unsupported configure() is flushing must abort
  // the NotSupportedError and reset the underlying decoder.
  fake_decoder->reset(v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());

  EXPECT_CALL(*fake_decoder->mock_decoder(), Reset_(_))
      .WillOnce([](base::OnceClosure& closure) { std::move(closure).Run(); });
  std::move(pending_eos_cb).Run(media::OkStatus());
  test::RunPendingTasks();

  EXPECT_EQ(fake_decoder->state(), V8CodecState::Enum::kUnconfigured);
}

TEST_F(VideoDecoderTest, CloseWhileFrozenDeletesDecoder) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();
  MockFunctionScope mock_functions(script_state);

  auto* decoder = CreateFakeDecoder(
      script_state, CreateVideoDecoderInit(script_state, mock_functions), es);
  ASSERT_FALSE(es.HadException());

  base::test::TestFuture<void> destroyed;
  base::test::TestFuture<void> init_done;
  decoder->SetupTrackingHardwareDecoder(destroyed.GetCallback(),
                                        init_done.GetRepeatingCallback());
  decoder->configure(CreateVideoConfig(), es);
  ASSERT_FALSE(es.HadException());
  ASSERT_TRUE(init_done.Wait());

  v8_scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  v8_scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
  ASSERT_TRUE(v8_scope.GetExecutionContext()->IsContextFrozenOrPaused());

  decoder->close(es);
  ASSERT_FALSE(es.HadException());

  EXPECT_TRUE(destroyed.Wait());

  v8_scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
  v8_scope.GetPage().GetPageScheduler()->SetPageVisible(true);
}

}  // namespace

}  // namespace blink
