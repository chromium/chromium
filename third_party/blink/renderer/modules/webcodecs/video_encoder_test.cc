// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webcodecs/video_encoder.h"

#include "base/run_loop.h"
#include "base/test/test_future.h"
#include "media/base/mock_filters.h"
#include "media/video/video_encoder_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_rect_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_encoded_video_chunk.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_hardware_preference.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_cssimagevalue_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_encoder_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_encoder_encode_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_encoder_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_encoder_support.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_frame_init.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/canvas/image_data.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/mock_function_scope.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/modules/webcodecs/codec_pressure_manager.h"
#include "third_party/blink/renderer/modules/webcodecs/codec_pressure_manager_provider.h"
#include "third_party/blink/renderer/modules/webcodecs/encoded_video_chunk.h"
#include "third_party/blink/renderer/modules/webcodecs/video_encoder.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/scheduler/public/page_scheduler.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

namespace {

using testing::_;
using testing::ByMove;
using testing::DoAll;
using testing::Return;
using testing::SaveArg;
using testing::WithArgs;

ACTION_P(RunClosure, closure) {
  scheduler::GetSequencedTaskRunnerForTesting()->PostTask(FROM_HERE,
                                                          std::move(closure));
}

class MockVideoEncoder : public VideoEncoder {
 public:
  MockVideoEncoder(ScriptState* script_state,
                   const VideoEncoderInit* init,
                   ExceptionState& exception_state)
      : VideoEncoder(script_state, init, exception_state) {}
  ~MockVideoEncoder() override = default;

  MOCK_METHOD((base::expected<std::unique_ptr<media::VideoEncoder>,
                              media::EncoderStatus>),
              CreateMediaVideoEncoder,
              (const ParsedConfig& config,
               media::GpuVideoAcceleratorFactories* gpu_factories,
               bool& is_platform_encoder),
              (override));
  MOCK_METHOD(std::unique_ptr<media::VideoEncoderMetricsProvider>,
              CreateVideoEncoderMetricsProvider,
              (),
              (const));

  // CallOnMediaENcoderInfoChanged() is necessary for VideoEncoderTest to call
  // VideoEncoder::OnMediaEncoderInfoChanged() because the function is a private
  // and VideoEncoderTest is not a friend of VideoEncoder.
  void CallOnMediaEncoderInfoChanged(
      const media::VideoEncoderInfo& encoder_info) {
    VideoEncoder::OnMediaEncoderInfoChanged(reset_count_, encoder_info);
  }
};

class VideoEncoderTest : public testing::Test {
 public:
  VideoEncoderTest() = default;
  ~VideoEncoderTest() override = default;
  test::TaskEnvironment task_environment_;
};

constexpr gfx::Size kEncodeSize(80, 60);

TEST_F(VideoEncoderTest, GetReadbackYuvColorSpace) {
  EXPECT_EQ(GetReadbackYuvColorSpace(gfx::ColorSpace()),
            gfx::ColorSpace::CreateREC709());

  EXPECT_EQ(GetReadbackYuvColorSpace(gfx::ColorSpace::CreateSRGB()),
            gfx::ColorSpace(gfx::ColorSpace::PrimaryID::BT709,
                            gfx::ColorSpace::TransferID::SRGB,
                            gfx::ColorSpace::MatrixID::BT709,
                            gfx::ColorSpace::RangeID::LIMITED));

  EXPECT_EQ(
      GetReadbackYuvColorSpace(gfx::ColorSpace(
          gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
          gfx::ColorSpace::MatrixID::GBR, gfx::ColorSpace::RangeID::FULL)),
      gfx::ColorSpace(
          gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
          gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::LIMITED));

  EXPECT_EQ(
      GetReadbackYuvColorSpace(gfx::ColorSpace(
          gfx::ColorSpace::PrimaryID::BT470M,
          gfx::ColorSpace::TransferID::GAMMA22, gfx::ColorSpace::MatrixID::RGB,
          gfx::ColorSpace::RangeID::FULL)),
      gfx::ColorSpace(gfx::ColorSpace::PrimaryID::BT470M,
                      gfx::ColorSpace::TransferID::GAMMA22,
                      gfx::ColorSpace::MatrixID::FCC,
                      gfx::ColorSpace::RangeID::LIMITED));

  EXPECT_EQ(
      GetReadbackYuvColorSpace(gfx::ColorSpace(
          gfx::ColorSpace::PrimaryID::BT470BG,
          gfx::ColorSpace::TransferID::GAMMA28, gfx::ColorSpace::MatrixID::RGB,
          gfx::ColorSpace::RangeID::FULL)),
      gfx::ColorSpace(gfx::ColorSpace::PrimaryID::BT470BG,
                      gfx::ColorSpace::TransferID::GAMMA28,
                      gfx::ColorSpace::MatrixID::BT470BG,
                      gfx::ColorSpace::RangeID::LIMITED));

  EXPECT_EQ(
      GetReadbackYuvColorSpace(gfx::ColorSpace(
          gfx::ColorSpace::PrimaryID::SMPTE170M,
          gfx::ColorSpace::TransferID::SMPTE170M,
          gfx::ColorSpace::MatrixID::RGB, gfx::ColorSpace::RangeID::FULL)),
      gfx::ColorSpace(gfx::ColorSpace::PrimaryID::SMPTE170M,
                      gfx::ColorSpace::TransferID::SMPTE170M,
                      gfx::ColorSpace::MatrixID::SMPTE170M,
                      gfx::ColorSpace::RangeID::LIMITED));

  EXPECT_EQ(
      GetReadbackYuvColorSpace(gfx::ColorSpace(
          gfx::ColorSpace::PrimaryID::SMPTE240M,
          gfx::ColorSpace::TransferID::SMPTE240M,
          gfx::ColorSpace::MatrixID::RGB, gfx::ColorSpace::RangeID::FULL)),
      gfx::ColorSpace(gfx::ColorSpace::PrimaryID::SMPTE240M,
                      gfx::ColorSpace::TransferID::SMPTE240M,
                      gfx::ColorSpace::MatrixID::SMPTE240M,
                      gfx::ColorSpace::RangeID::LIMITED));

  EXPECT_EQ(GetReadbackYuvColorSpace(gfx::ColorSpace::CreateHDR10()),
            gfx::ColorSpace(gfx::ColorSpace::PrimaryID::BT2020,
                            gfx::ColorSpace::TransferID::PQ,
                            gfx::ColorSpace::MatrixID::BT2020_NCL,
                            gfx::ColorSpace::RangeID::LIMITED));

  const gfx::ColorSpace yuv_color_space(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::BT709,
      gfx::ColorSpace::MatrixID::SMPTE170M, gfx::ColorSpace::RangeID::FULL);
  EXPECT_EQ(
      GetReadbackYuvColorSpace(yuv_color_space),
      yuv_color_space.GetWithMatrixAndRange(yuv_color_space.GetMatrixID(),
                                            gfx::ColorSpace::RangeID::LIMITED));
}

VideoEncoderConfig* CreateConfig() {
  auto* config = MakeGarbageCollected<VideoEncoderConfig>();
  config->setCodec("vp8");
  config->setWidth(kEncodeSize.width());
  config->setHeight(kEncodeSize.height());
  return config;
}

VideoEncoder* CreateEncoder(ScriptState* script_state,
                            const VideoEncoderInit* init,
                            ExceptionState& exception_state) {
  return MakeGarbageCollected<VideoEncoder>(script_state, init,
                                            exception_state);
}

MockVideoEncoder* CreateMockEncoder(ScriptState* script_state,
                                    VideoEncoderInit* init,
                                    ExceptionState& exception_state) {
  return MakeGarbageCollected<MockVideoEncoder>(script_state, init,
                                                exception_state);
}

VideoEncoderInit* CreateInit(ScriptState* script_state,
                             ScriptFunction* output_callback,
                             ScriptFunction* error_callback) {
  auto* init = MakeGarbageCollected<VideoEncoderInit>();
  init->setOutput(V8EncodedVideoChunkOutputCallback::Create(
      output_callback->ToV8Function(script_state)));
  init->setError(V8WebCodecsErrorCallback::Create(
      error_callback->ToV8Function(script_state)));
  return init;
}

VideoFrame* MakeVideoFrame(
    ScriptState* script_state,
    int width,
    int height,
    int timestamp,
    std::optional<gfx::Rect> visible_rect = std::nullopt,
    std::optional<uint64_t> duration = std::nullopt,
    media::VideoTransformation transformation = media::kNoTransformation) {
  std::vector<uint8_t> data(width * height * 4);
  NotShared<DOMUint8ClampedArray> data_u8(DOMUint8ClampedArray::Create(data));

  ImageData* image_data =
      ImageData::Create(data_u8, width, IGNORE_EXCEPTION_FOR_TESTING);

  if (!image_data)
    return nullptr;

  ImageBitmap* image_bitmap = MakeGarbageCollected<ImageBitmap>(
      image_data, std::nullopt, ImageBitmapOptions::Create());

  VideoFrameInit* video_frame_init = VideoFrameInit::Create();
  video_frame_init->setTimestamp(timestamp);
  if (duration) {
    video_frame_init->setDuration(*duration);
  }
  if (visible_rect) {
    auto* dom_rect = DOMRectInit::Create();
    dom_rect->setX(visible_rect->x());
    dom_rect->setY(visible_rect->y());
    dom_rect->setWidth(visible_rect->width());
    dom_rect->setHeight(visible_rect->height());
    video_frame_init->setVisibleRect(dom_rect);
  }
  if (transformation != media::kNoTransformation) {
    video_frame_init->setRotation(transformation.rotation);
    video_frame_init->setFlip(transformation.mirrored);
  }

  auto* source = MakeGarbageCollected<V8CanvasImageSource>(image_bitmap);

  return VideoFrame::Create(script_state, source, video_frame_init,
                            IGNORE_EXCEPTION_FOR_TESTING);
}

TEST_F(VideoEncoderTest, RejectFlushAfterClose) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateEncoder(script_state, init, es);
  ASSERT_FALSE(es.HadException());

  auto* config = CreateConfig();
  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());
  {
    // We need this to make sure that configuration has completed.
    auto promise = encoder->flush(script_state, es);
    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());
  }

  encoder->encode(
      MakeVideoFrame(script_state, config->width(), config->height(), 1),
      MakeGarbageCollected<VideoEncoderEncodeOptions>(), es);

  ScriptPromiseTester tester(script_state, encoder->flush(script_state, es));
  ASSERT_FALSE(es.HadException());
  ASSERT_FALSE(tester.IsFulfilled());
  ASSERT_FALSE(tester.IsRejected());

  encoder->close(es);

  ThreadState::Current()->CollectAllGarbageForTesting();

  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsRejected());
}

TEST_F(VideoEncoderTest, FlushPromiseCreatedInCallerContext) {
  // Create and configure the codec in one context.
  V8TestingScope creator_scope;
  MockFunctionScope mock_function(creator_scope.GetScriptState());
  auto* init =
      CreateInit(creator_scope.GetScriptState(), mock_function.ExpectNoCall(),
                 mock_function.ExpectNoCall());
  auto* encoder = CreateEncoder(creator_scope.GetScriptState(), init,
                                creator_scope.GetExceptionState());
  encoder->configure(CreateConfig(), creator_scope.GetExceptionState());
  ASSERT_FALSE(creator_scope.GetExceptionState().HadException());

  // Call `flush()` from a different context.
  V8TestingScope caller_scope;
  auto promise = encoder->flush(caller_scope.GetScriptState(),
                                caller_scope.GetExceptionState());
  ASSERT_FALSE(caller_scope.GetExceptionState().HadException());
  // The promise must belong to the caller's context, not the creator's.
  EXPECT_EQ(promise.V8Promise()->GetCreationContextChecked(),
            caller_scope.GetContext());
}

TEST_F(VideoEncoderTest, CodecReclamation) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);

  auto& pressure_manager_provider =
      CodecPressureManagerProvider::From(*v8_scope.GetExecutionContext());

  auto* decoder_pressure_manager =
      pressure_manager_provider.GetDecoderPressureManager();
  auto* encoder_pressure_manager =
      pressure_manager_provider.GetEncoderPressureManager();

  // Create a video encoder.
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);
  ASSERT_FALSE(es.HadException());

  // Simulate backgrounding to enable reclamation.
  if (!encoder->is_backgrounded_for_testing()) {
    encoder->SimulateLifecycleStateForTesting(
        scheduler::SchedulingLifecycleState::kHidden);
    DCHECK(encoder->is_backgrounded_for_testing());
  }

  // Make sure VideoEncoder doesn't apply pressure by default.
  EXPECT_FALSE(encoder->is_applying_codec_pressure());
  ASSERT_EQ(0u, encoder_pressure_manager->pressure_for_testing());
  ASSERT_EQ(0u, decoder_pressure_manager->pressure_for_testing());

  auto* config = CreateConfig();
  media::MockVideoEncoder* first_mock_media_encoder = nullptr;
  {
    base::RunLoop run_loop;
    auto media_encoder = std::make_unique<media::MockVideoEncoder>();
    first_mock_media_encoder = media_encoder.get();

    EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
        .WillOnce(DoAll(
            [encoder = encoder]() {
              media::VideoEncoderInfo info;
              info.implementation_name = "MockEncoderName";
              info.is_hardware_accelerated = true;
              encoder->CallOnMediaEncoderInfoChanged(info);
            },
            Return(ByMove(std::unique_ptr<media::VideoEncoder>(
                std::move(media_encoder))))));
    EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
        .WillOnce(Return(ByMove(
            std::make_unique<media::MockVideoEncoderMetricsProvider>())));
    EXPECT_CALL(*first_mock_media_encoder, Initialize(_, _, _, _, _))
        .WillOnce(
            WithArgs<4>([quit_closure = run_loop.QuitWhenIdleClosure()](
                            media::VideoEncoder::EncoderStatusCB done_cb) {
              scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                  FROM_HERE, blink::BindOnce(std::move(done_cb),
                                             media::EncoderStatus::Codes::kOk));
              scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                  FROM_HERE, std::move(quit_closure));
            }));

    encoder->configure(config, es);
    ASSERT_FALSE(es.HadException());
    run_loop.Run();
  }

  // Make sure VideoEncoders apply pressure when configured with a HW encoder.
  EXPECT_TRUE(encoder->is_applying_codec_pressure());
  ASSERT_EQ(1u, encoder_pressure_manager->pressure_for_testing());
  ASSERT_EQ(0u, decoder_pressure_manager->pressure_for_testing());

  // Change codec to avoid a pure reconfigure.
  config->setCodec("avc1.42001E");
  {
    base::RunLoop run_loop;

    auto media_encoder = std::make_unique<media::MockVideoEncoder>();
    media::MockVideoEncoder* second_media_encoder = media_encoder.get();

    EXPECT_CALL(*first_mock_media_encoder, Flush(_))
        .WillOnce([](media::VideoEncoder::EncoderStatusCB done_cb) {
          scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
              FROM_HERE, blink::BindOnce(std::move(done_cb),
                                         media::EncoderStatus::Codes::kOk));
        });
    EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
        .WillOnce(DoAll(
            [encoder = encoder]() {
              media::VideoEncoderInfo info;
              info.implementation_name = "MockEncoderName";
              info.is_hardware_accelerated = false;
              encoder->CallOnMediaEncoderInfoChanged(info);
            },
            Return(ByMove(std::unique_ptr<media::VideoEncoder>(
                std::move(media_encoder))))));
    EXPECT_CALL(*second_media_encoder, Initialize(_, _, _, _, _))
        .WillOnce(
            WithArgs<4>([quit_closure = run_loop.QuitWhenIdleClosure()](
                            media::VideoEncoder::EncoderStatusCB done_cb) {
              scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                  FROM_HERE, blink::BindOnce(std::move(done_cb),
                                             media::EncoderStatus::Codes::kOk));
              scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                  FROM_HERE, std::move(quit_closure));
            }));

    encoder->configure(config, es);
    ASSERT_FALSE(es.HadException());
    run_loop.Run();
  }

  // Make sure the pressure is released when reconfigured with a SW encoder.
  EXPECT_FALSE(encoder->is_applying_codec_pressure());
  ASSERT_EQ(0u, encoder_pressure_manager->pressure_for_testing());
  ASSERT_EQ(0u, decoder_pressure_manager->pressure_for_testing());
}

TEST_F(
    VideoEncoderTest,
    ConfigureAndEncode_CallVideoEncoderMetricsProviderInitializeAndIncrementEncodedFrameCount) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);

  // Create a video encoder.
  auto* init = CreateInit(script_state, mock_function.ExpectCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);

  auto* config = CreateConfig();
  base::RunLoop run_loop;
  media::VideoEncoder::OutputCB output_cb;
  auto media_encoder = std::make_unique<media::MockVideoEncoder>();
  media::MockVideoEncoder* mock_media_encoder = media_encoder.get();
  auto encoder_metrics_provider =
      std::make_unique<media::MockVideoEncoderMetricsProvider>();
  media::MockVideoEncoderMetricsProvider* mock_encoder_metrics_provider =
      encoder_metrics_provider.get();
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(DoAll(
          [encoder = encoder]() {
            media::VideoEncoderInfo info;
            info.implementation_name = "MockEncoderName";
            info.is_hardware_accelerated = false;
            encoder->CallOnMediaEncoderInfoChanged(info);
          },
          Return(ByMove(std::unique_ptr<media::VideoEncoder>(
              std::move(media_encoder))))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(ByMove(std::move(encoder_metrics_provider))));
  EXPECT_CALL(
      *mock_encoder_metrics_provider,
      MockInitialize(media::VideoCodecProfile::VP8PROFILE_ANY, kEncodeSize,
                     false, media::SVCScalabilityMode::kL1T1));
  EXPECT_CALL(*mock_media_encoder, Initialize(_, _, _, _, _))
      .WillOnce(DoAll(
          SaveArg<3>(&output_cb),
          WithArgs<4>([quit_closure = run_loop.QuitWhenIdleClosure()](
                          media::VideoEncoder::EncoderStatusCB done_cb) {
            scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                FROM_HERE, blink::BindOnce(std::move(done_cb),
                                           media::EncoderStatus::Codes::kOk));
          })));
  encoder->configure(config, es);
  EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
      .WillOnce(WithArgs<2>([output_cb = &output_cb](
                                media::VideoEncoder::EncoderStatusCB done_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, blink::BindOnce(std::move(done_cb),
                                       media::EncoderStatus::Codes::kOk));
        media::VideoEncoderOutput out;
        out.data = base::HeapArray<uint8_t>::Uninit(100);
        out.key_frame = true;
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE,
            blink::BindOnce(*output_cb, std::move(out), std::nullopt));
      }));

  EXPECT_CALL(*mock_encoder_metrics_provider, MockIncrementEncodedFrameCount())
      .WillOnce([quit_closure = run_loop.QuitWhenIdleClosure()] {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, std::move(quit_closure));
      });
  encoder->encode(
      MakeVideoFrame(script_state, config->width(), config->height(), 1),
      MakeGarbageCollected<VideoEncoderEncodeOptions>(), es);
  run_loop.Run();
}

TEST_F(VideoEncoderTest,
       ConfigureTwice_CallVideoEncoderMetricsProviderInitializeTwice) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);

  // Create a video encoder.
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);

  auto* config = CreateConfig();
  base::RunLoop run_loop;
  media::VideoEncoder::OutputCB output_cb;
  auto media_encoder = std::make_unique<media::MockVideoEncoder>();
  media::MockVideoEncoder* mock_media_encoder = media_encoder.get();
  auto encoder_metrics_provider =
      std::make_unique<media::MockVideoEncoderMetricsProvider>();
  media::MockVideoEncoderMetricsProvider* mock_encoder_metrics_provider =
      encoder_metrics_provider.get();
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(DoAll(
          [encoder = encoder]() {
            media::VideoEncoderInfo info;
            info.implementation_name = "MockEncoderName";
            info.is_hardware_accelerated = false;
            encoder->CallOnMediaEncoderInfoChanged(info);
          },
          Return(ByMove(std::unique_ptr<media::VideoEncoder>(
              std::move(media_encoder))))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(ByMove(std::move(encoder_metrics_provider))));
  EXPECT_CALL(
      *mock_encoder_metrics_provider,
      MockInitialize(media::VideoCodecProfile::VP8PROFILE_ANY, kEncodeSize,
                     false, media::SVCScalabilityMode::kL1T1))
      .Times(2);
  EXPECT_CALL(*mock_media_encoder, Initialize(_, _, _, _, _))
      .WillOnce(DoAll(
          SaveArg<3>(&output_cb),
          WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
            scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                FROM_HERE, blink::BindOnce(std::move(done_cb),
                                           media::EncoderStatus::Codes::kOk));
          })));
  encoder->configure(config, es);
  EXPECT_CALL(*mock_media_encoder, Flush(_))
      .WillOnce([](media::VideoEncoder::EncoderStatusCB done_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, blink::BindOnce(std::move(done_cb),
                                       media::EncoderStatus::Codes::kOk));
      });
  EXPECT_CALL(*mock_media_encoder, ChangeOptions(_, _, _))
      .WillOnce(WithArgs<2>([quit_closure = run_loop.QuitWhenIdleClosure()](
                                media::VideoEncoder::EncoderStatusCB done_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, blink::BindOnce(std::move(done_cb),
                                       media::EncoderStatus::Codes::kOk));
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, std::move(quit_closure));
      }));
  encoder->configure(config, es);
  run_loop.Run();
}

TEST_F(VideoEncoderTest,
       InitializeFailure_CallVideoEncoderMetricsProviderSetError) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);

  // Create a video encoder.
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);

  auto* config = CreateConfig();
  base::RunLoop run_loop;
  media::VideoEncoder::OutputCB output_cb;
  auto media_encoder = std::make_unique<media::MockVideoEncoder>();
  media::MockVideoEncoder* mock_media_encoder = media_encoder.get();
  auto encoder_metrics_provider =
      std::make_unique<media::MockVideoEncoderMetricsProvider>();
  media::MockVideoEncoderMetricsProvider* mock_encoder_metrics_provider =
      encoder_metrics_provider.get();
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(DoAll(
          [encoder = encoder]() {
            media::VideoEncoderInfo info;
            info.implementation_name = "MockEncoderName";
            info.is_hardware_accelerated = false;
            encoder->CallOnMediaEncoderInfoChanged(info);
          },
          Return(ByMove(std::unique_ptr<media::VideoEncoder>(
              std::move(media_encoder))))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(ByMove(std::move(encoder_metrics_provider))));
  EXPECT_CALL(
      *mock_encoder_metrics_provider,
      MockInitialize(media::VideoCodecProfile::VP8PROFILE_ANY, kEncodeSize,
                     false, media::SVCScalabilityMode::kL1T1));
  EXPECT_CALL(*mock_media_encoder, Initialize(_, _, _, _, _))
      .WillOnce(WithArgs<4>([quit_closure = run_loop.QuitWhenIdleClosure()](
                                media::VideoEncoder::EncoderStatusCB done_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE,
            blink::BindOnce(
                std::move(done_cb),
                media::EncoderStatus::Codes::kEncoderUnsupportedConfig));
      }));
  EXPECT_CALL(*mock_encoder_metrics_provider, MockSetError(_))
      .WillOnce(RunClosure(run_loop.QuitWhenIdleClosure()));
  encoder->configure(config, es);
  run_loop.Run();
}

TEST_F(VideoEncoderTest, NoAvailableMediaVideoEncoder) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);

  // Create a video encoder.
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);
  auto* config = CreateConfig();
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(Return(base::unexpected(media::EncoderStatus(
          media::EncoderStatus::Codes::kEncoderUnsupportedProfile))));
  encoder->configure(config, es);
  test::RunPendingTasks();
}

TEST_F(VideoEncoderTest, EncodePreservesVisibleRect) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);

  auto* init = CreateInit(script_state, mock_function.ExpectCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);

  const gfx::Rect kVisibleRect(10, 10, 60, 40);
  auto* config = CreateConfig();
  config->setWidth(kVisibleRect.width());
  config->setHeight(kVisibleRect.height());

  base::RunLoop run_loop;
  media::VideoEncoder::OutputCB output_cb;
  auto media_encoder = std::make_unique<media::MockVideoEncoder>();
  media::MockVideoEncoder* mock_media_encoder = media_encoder.get();
  auto encoder_metrics_provider =
      std::make_unique<media::MockVideoEncoderMetricsProvider>();

  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(DoAll(
          [encoder = encoder]() {
            media::VideoEncoderInfo info;
            info.implementation_name = "MockEncoderName";
            info.is_hardware_accelerated = false;
            encoder->CallOnMediaEncoderInfoChanged(info);
          },
          Return(ByMove(std::unique_ptr<media::VideoEncoder>(
              std::move(media_encoder))))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(ByMove(std::move(encoder_metrics_provider))));
  EXPECT_CALL(*mock_media_encoder, Initialize(_, _, _, _, _))
      .WillOnce(DoAll(
          SaveArg<3>(&output_cb),
          WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
            scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                FROM_HERE, blink::BindOnce(std::move(done_cb),
                                           media::EncoderStatus::Codes::kOk));
          })));
  encoder->configure(config, es);

  EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
      .WillOnce(
          WithArgs<0, 2>([&](scoped_refptr<media::VideoFrame> frame,
                             media::VideoEncoder::EncoderStatusCB done_cb) {
            EXPECT_EQ(frame->visible_rect(), kVisibleRect);
            EXPECT_EQ(frame->natural_size(), kVisibleRect.size());
            scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                FROM_HERE, blink::BindOnce(std::move(done_cb),
                                           media::EncoderStatus::Codes::kOk));
            media::VideoEncoderOutput out;
            out.data = base::HeapArray<uint8_t>::Uninit(100);
            out.key_frame = true;
            scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                FROM_HERE,
                blink::BindOnce(output_cb, std::move(out), std::nullopt));
          }));

  EXPECT_CALL(*mock_media_encoder, Flush(_))
      .WillOnce([](media::VideoEncoder::EncoderStatusCB done_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, blink::BindOnce(std::move(done_cb),
                                       media::EncoderStatus::Codes::kOk));
      });

  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 1, kVisibleRect),
                  MakeGarbageCollected<VideoEncoderEncodeOptions>(), es);

  ScriptPromiseTester tester(script_state, encoder->flush(script_state, es));
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

class ChunkCollector : public ScriptFunction {
 public:
  explicit ChunkCollector(v8::Isolate* isolate) : isolate_(isolate) {}

  ScriptValue Call(ScriptState* script_state, ScriptValue args) override {
    auto* chunk = V8EncodedVideoChunk::ToWrappable(isolate_, args.V8Value());
    EXPECT_TRUE(chunk);
    if (chunk) {
      chunks_.emplace_back(chunk->timestamp(), chunk->duration());
    }
    return ScriptValue();
  }

  const Vector<std::pair<int64_t, std::optional<uint64_t>>>& chunks() const {
    return chunks_;
  }

 private:
  raw_ptr<v8::Isolate> const isolate_;
  Vector<std::pair<int64_t, std::optional<uint64_t>>> chunks_;
};

TEST_F(VideoEncoderTest, EncodePreservesFrameDuration) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);
  auto* collector =
      MakeGarbageCollected<ChunkCollector>(script_state->GetIsolate());
  auto* init =
      CreateInit(script_state, collector, mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);
  ASSERT_FALSE(es.HadException());

  auto* config = CreateConfig();
  media::VideoEncoder::OutputCB output_cb;

  auto setup_mock_encoder = [&]() -> media::MockVideoEncoder* {
    auto media_encoder = std::make_unique<media::MockVideoEncoder>();
    media::MockVideoEncoder* mock_ptr = media_encoder.get();
    EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
        .WillOnce(DoAll(
            [encoder]() {
              media::VideoEncoderInfo info;
              info.implementation_name = "MockEncoderName";
              info.is_hardware_accelerated = false;
              encoder->CallOnMediaEncoderInfoChanged(info);
            },
            Return(ByMove(std::unique_ptr<media::VideoEncoder>(
                std::move(media_encoder))))));
    EXPECT_CALL(*mock_ptr, Initialize(_, _, _, _, _))
        .WillOnce(DoAll(
            SaveArg<3>(&output_cb),
            WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
              scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                  FROM_HERE, blink::BindOnce(std::move(done_cb),
                                             media::EncoderStatus::Codes::kOk));
            })));
    return mock_ptr;
  };

  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(
          ByMove(std::make_unique<media::MockVideoEncoderMetricsProvider>())));
  media::MockVideoEncoder* mock_media_encoder = setup_mock_encoder();
  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());

  auto emit_output = [&](int64_t timestamp_us) {
    media::VideoEncoderOutput out;
    out.data = base::HeapArray<uint8_t>::Uninit(10);
    out.key_frame = true;
    out.timestamp = base::Microseconds(timestamp_us);
    scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
        FROM_HERE, blink::BindOnce(output_cb, std::move(out), std::nullopt));
  };

  auto ack_encode = [](media::VideoEncoder::EncoderStatusCB done_cb) {
    scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
        FROM_HERE,
        blink::BindOnce(std::move(done_cb), media::EncoderStatus::Codes::kOk));
  };

  // Expect 7 encodes before reset:
  // 1. timestamp=0, duration=std::nullopt (unset) -> emitted immediately
  // 2. timestamp=10, duration=0 (zero) -> emitted immediately
  // 3. timestamp=100, duration=111 (duplicate ts #1) -> emitted immediately
  // 4. timestamp=100, duration=222 (duplicate ts #2) -> emitted immediately
  // 5. timestamp=200, duration=333 (reordered #1) -> held until #6
  // 6. timestamp=300, duration=444 (reordered #2) -> emits 300 then 200
  // 7. timestamp=400, duration=555 (unconsumed before reset) -> not emitted
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<2>([&](media::VideoEncoder::EncoderStatusCB done_cb) {
              ack_encode(std::move(done_cb));
              emit_output(0);
            }));
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<2>([&](media::VideoEncoder::EncoderStatusCB done_cb) {
              ack_encode(std::move(done_cb));
              emit_output(10);
            }));
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<2>([&](media::VideoEncoder::EncoderStatusCB done_cb) {
              ack_encode(std::move(done_cb));
              emit_output(100);
            }));
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<2>([&](media::VideoEncoder::EncoderStatusCB done_cb) {
              ack_encode(std::move(done_cb));
              emit_output(100);
            }));
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(WithArgs<2>(ack_encode));
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<2>([&](media::VideoEncoder::EncoderStatusCB done_cb) {
              ack_encode(std::move(done_cb));
              emit_output(300);
              emit_output(200);
            }));
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(WithArgs<2>(ack_encode));
    EXPECT_CALL(*mock_media_encoder, Flush(_)).WillOnce(ack_encode);
  }

  auto* opts = MakeGarbageCollected<VideoEncoderEncodeOptions>();
  encoder->encode(
      MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(), 0,
                     std::nullopt, std::nullopt),
      opts, es);
  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 10, std::nullopt, 0),
                  opts, es);
  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 100, std::nullopt, 111),
                  opts, es);
  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 100, std::nullopt, 222),
                  opts, es);
  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 200, std::nullopt, 333),
                  opts, es);
  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 300, std::nullopt, 444),
                  opts, es);
  encoder->encode(MakeVideoFrame(script_state, kEncodeSize.width(),
                                 kEncodeSize.height(), 400, std::nullopt, 555),
                  opts, es);

  {
    ScriptPromiseTester tester(script_state, encoder->flush(script_state, es));
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());
  }

  // Now reset and reconfigure. The unconsumed frame at timestamp=400
  // (duration=555) must not leak into encodes after reset().
  encoder->reset(es);
  ASSERT_FALSE(es.HadException());

  media::MockVideoEncoder* second_mock_encoder = setup_mock_encoder();
  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());

  EXPECT_CALL(*second_mock_encoder, Encode(_, _, _))
      .WillOnce(WithArgs<2>([&](media::VideoEncoder::EncoderStatusCB done_cb) {
        ack_encode(std::move(done_cb));
        emit_output(400);
      }));
  EXPECT_CALL(*second_mock_encoder, Flush(_)).WillOnce(ack_encode);

  encoder->encode(
      MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(),
                     400, std::nullopt, std::nullopt),
      opts, es);
  {
    ScriptPromiseTester tester(script_state, encoder->flush(script_state, es));
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());
  }

  using Pair = std::pair<int64_t, std::optional<uint64_t>>;
  EXPECT_THAT(
      collector->chunks(),
      testing::ElementsAre(Pair(0, std::nullopt), Pair(10, 0), Pair(100, 111),
                           Pair(100, 222), Pair(300, 444), Pair(200, 333),
                           Pair(400, std::nullopt)));
}

TEST_F(VideoEncoderTest,
       EncodeForcesKeyFrameOnOrientationChangeAfterReconfigure) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);
  auto* collector =
      MakeGarbageCollected<ChunkCollector>(script_state->GetIsolate());
  auto* init =
      CreateInit(script_state, collector, mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);
  ASSERT_FALSE(es.HadException());

  auto* config = CreateConfig();
  media::VideoEncoder::OutputCB output_cb;

  auto media_encoder = std::make_unique<media::MockVideoEncoder>();
  media::MockVideoEncoder* mock_media_encoder = media_encoder.get();
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(DoAll(
          [encoder]() {
            media::VideoEncoderInfo info;
            info.implementation_name = "MockEncoderName";
            info.is_hardware_accelerated = false;
            encoder->CallOnMediaEncoderInfoChanged(info);
          },
          Return(ByMove(std::unique_ptr<media::VideoEncoder>(
              std::move(media_encoder))))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(
          ByMove(std::make_unique<media::MockVideoEncoderMetricsProvider>())));
  EXPECT_CALL(*mock_media_encoder, Initialize(_, _, _, _, _))
      .WillOnce(DoAll(
          SaveArg<3>(&output_cb),
          WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
            scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
                FROM_HERE, blink::BindOnce(std::move(done_cb),
                                           media::EncoderStatus::Codes::kOk));
          })));

  auto emit_output = [&](int64_t timestamp_us, bool key_frame) {
    media::VideoEncoderOutput out;
    out.data = base::HeapArray<uint8_t>::Uninit(10);
    out.key_frame = key_frame;
    out.timestamp = base::Microseconds(timestamp_us);
    scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
        FROM_HERE, blink::BindOnce(output_cb, std::move(out), std::nullopt));
  };

  auto ack_op = [](media::VideoEncoder::EncoderStatusCB done_cb) {
    scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
        FROM_HERE,
        blink::BindOnce(std::move(done_cb), media::EncoderStatus::Codes::kOk));
  };

  {
    testing::InSequence seq;
    // 1. Initial encode (90 deg, flipped).
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<1, 2>([&](const media::VideoEncoder::EncodeOptions& opts,
                               media::VideoEncoder::EncoderStatusCB done_cb) {
              EXPECT_TRUE(opts.key_frame);
              ack_op(std::move(done_cb));
              emit_output(0, /*key_frame=*/true);
            }));

    // 2. First reconfigure (Flush + ChangeOptions).
    EXPECT_CALL(*mock_media_encoder, Flush(_)).WillOnce(ack_op);
    EXPECT_CALL(*mock_media_encoder, ChangeOptions(_, _, _))
        .WillOnce(
            WithArgs<1, 2>([&](media::VideoEncoder::OutputCB new_output_cb,
                               media::VideoEncoder::EncoderStatusCB done_cb) {
              output_cb = std::move(new_output_cb);
              ack_op(std::move(done_cb));
            }));

    // 3. Encode after reconfigure with the SAME orientation -> not forced key.
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<1, 2>([&](const media::VideoEncoder::EncodeOptions& opts,
                               media::VideoEncoder::EncoderStatusCB done_cb) {
              EXPECT_FALSE(opts.key_frame);
              ack_op(std::move(done_cb));
              emit_output(10, /*key_frame=*/false);
            }));

    // 4. Second reconfigure (Flush + ChangeOptions).
    EXPECT_CALL(*mock_media_encoder, Flush(_)).WillOnce(ack_op);
    EXPECT_CALL(*mock_media_encoder, ChangeOptions(_, _, _))
        .WillOnce(
            WithArgs<1, 2>([&](media::VideoEncoder::OutputCB new_output_cb,
                               media::VideoEncoder::EncoderStatusCB done_cb) {
              output_cb = std::move(new_output_cb);
              ack_op(std::move(done_cb));
            }));

    // 5. Encode after reconfigure with a NEW orientation -> forced key frame!
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<1, 2>([&](const media::VideoEncoder::EncodeOptions& opts,
                               media::VideoEncoder::EncoderStatusCB done_cb) {
              EXPECT_TRUE(opts.key_frame);
              ack_op(std::move(done_cb));
              emit_output(20, /*key_frame=*/true);
            }));

    // 6. Subsequent encode with the same new orientation -> not forced key.
    EXPECT_CALL(*mock_media_encoder, Encode(_, _, _))
        .WillOnce(
            WithArgs<1, 2>([&](const media::VideoEncoder::EncodeOptions& opts,
                               media::VideoEncoder::EncoderStatusCB done_cb) {
              EXPECT_FALSE(opts.key_frame);
              ack_op(std::move(done_cb));
              emit_output(30, /*key_frame=*/false);
            }));

    EXPECT_CALL(*mock_media_encoder, Flush(_)).WillOnce(ack_op);
  }

  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());

  auto* opts = MakeGarbageCollected<VideoEncoderEncodeOptions>();
  const media::VideoTransformation kTransform1(media::VIDEO_ROTATION_90, true);
  const media::VideoTransformation kTransform2(media::VIDEO_ROTATION_270,
                                               false);

  encoder->encode(
      MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(), 0,
                     std::nullopt, std::nullopt, kTransform1),
      opts, es);
  ASSERT_FALSE(es.HadException());

  // Changing orientation without configure() must throw DataError.
  {
    DummyExceptionStateForTesting dummy_es;
    auto* mismatched_frame =
        MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(),
                       5, std::nullopt, std::nullopt, kTransform2);
    encoder->encode(mismatched_frame, opts, dummy_es);
    EXPECT_TRUE(dummy_es.HadException());
    EXPECT_EQ(dummy_es.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kDataError);
    mismatched_frame->close();
  }

  // A synchronously invalid configure() must not reset active orientation.
  {
    DummyExceptionStateForTesting dummy_es;
    auto* bad_config = CreateConfig();
    bad_config->setWidth(0);
    encoder->configure(bad_config, dummy_es);
    EXPECT_TRUE(dummy_es.HadException());

    DummyExceptionStateForTesting encode_es;
    auto* mismatched_frame =
        MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(),
                       6, std::nullopt, std::nullopt, kTransform2);
    encoder->encode(mismatched_frame, opts, encode_es);
    EXPECT_TRUE(encode_es.HadException());
    EXPECT_EQ(encode_es.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kDataError);
    mismatched_frame->close();
  }

  // Reconfigure and encode with the same orientation.
  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());
  encoder->encode(
      MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(),
                     10, std::nullopt, std::nullopt, kTransform1),
      opts, es);
  ASSERT_FALSE(es.HadException());

  // Reconfigure and encode with a different orientation.
  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());
  encoder->encode(
      MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(),
                     20, std::nullopt, std::nullopt, kTransform2),
      opts, es);
  ASSERT_FALSE(es.HadException());
  encoder->encode(
      MakeVideoFrame(script_state, kEncodeSize.width(), kEncodeSize.height(),
                     30, std::nullopt, std::nullopt, kTransform2),
      opts, es);
  ASSERT_FALSE(es.HadException());

  ScriptPromiseTester tester(script_state, encoder->flush(script_state, es));
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  EXPECT_EQ(collector->chunks().size(), 4u);
}

TEST_F(VideoEncoderTest, SoftwareEncoderCallbacksDeferredWhileFrozenOrPaused) {
  for (bool freeze : {true, false}) {
    SCOPED_TRACE(freeze ? "Frozen" : "Paused");
    V8TestingScope v8_scope;
    auto& es = v8_scope.GetExceptionState();
    auto* script_state = v8_scope.GetScriptState();

    MockFunctionScope mock_function(script_state);
    auto* collector =
        MakeGarbageCollected<ChunkCollector>(script_state->GetIsolate());
    auto* init =
        CreateInit(script_state, collector, mock_function.ExpectNoCall());
    auto* encoder = CreateEncoder(script_state, init, es);
    ASSERT_FALSE(es.HadException());

    auto* config = CreateConfig();
    encoder->configure(config, es);
    ASSERT_FALSE(es.HadException());

    {
      auto promise = encoder->flush(script_state, es);
      ScriptPromiseTester tester(script_state, promise);
      tester.WaitUntilSettled();
      ASSERT_TRUE(tester.IsFulfilled());
    }

    if (freeze) {
      v8_scope.GetPage().GetPageScheduler()->SetPageVisible(false);
      v8_scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
    } else {
      v8_scope.GetPage().SetPaused(true);
    }

    encoder->encode(
        MakeVideoFrame(script_state, config->width(), config->height(), 100),
        MakeGarbageCollected<VideoEncoderEncodeOptions>(), es);
    ASSERT_FALSE(es.HadException());
    auto flush_promise = encoder->flush(script_state, es);
    ASSERT_FALSE(es.HadException());
    auto support_promise =
        VideoEncoder::isConfigSupported(script_state, config, es);
    ASSERT_FALSE(es.HadException());

    task_environment_.RunUntilIdle();
    v8_scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(collector->chunks().empty());
    EXPECT_EQ(v8::Promise::kPending, flush_promise.V8Promise()->State());
    EXPECT_EQ(v8::Promise::kPending, support_promise.V8Promise()->State());

    if (freeze) {
      v8_scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
      v8_scope.GetPage().GetPageScheduler()->SetPageVisible(true);
    } else {
      v8_scope.GetPage().SetPaused(false);
    }

    ScriptPromiseTester flush_tester(script_state, flush_promise);
    flush_tester.WaitUntilSettled();
    EXPECT_TRUE(flush_tester.IsFulfilled());
    EXPECT_EQ(1u, collector->chunks().size());

    ScriptPromiseTester support_tester(script_state, support_promise);
    support_tester.WaitUntilSettled();
    EXPECT_TRUE(support_tester.IsFulfilled());
  }
}

TEST_F(VideoEncoderTest, MediaEncoderDeletedAsynchronouslyOnGC) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  base::RunLoop dtor_run_loop;
  bool media_encoder_destroyed = false;
  WeakPersistent<MockVideoEncoder> weak_encoder;
  {
    MockFunctionScope mock_function(script_state);
    auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                            mock_function.ExpectNoCall());
    auto* encoder = CreateMockEncoder(script_state, init, es);
    ASSERT_FALSE(es.HadException());
    weak_encoder = encoder;

    auto media_encoder = std::make_unique<media::MockVideoEncoder>();
    auto* mock_media_encoder = media_encoder.get();
    EXPECT_CALL(*mock_media_encoder, Dtor()).WillOnce([&] {
      media_encoder_destroyed = true;
      dtor_run_loop.Quit();
    });
    EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
        .WillOnce(Return(ByMove(
            std::unique_ptr<media::VideoEncoder>(std::move(media_encoder)))));
    EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
        .WillOnce(Return(ByMove(
            std::make_unique<media::MockVideoEncoderMetricsProvider>())));
    EXPECT_CALL(*mock_media_encoder, Initialize(_, _, _, _, _))
        .WillOnce(WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
          std::move(done_cb).Run(media::EncoderStatus::Codes::kOk);
        }));

    auto* config = CreateConfig();
    config->setHardwareAcceleration(
        V8HardwarePreference::Enum::kPreferSoftware);
    encoder->configure(config, es);
    ASSERT_FALSE(es.HadException());
    EXPECT_FALSE(encoder->HasPendingActivity());
  }

  // Collecting the encoder must defer `media_encoder_` deletion via DeleteSoon
  // rather than destroying it synchronously during GC sweeping.
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_EQ(weak_encoder.Get(), nullptr);
  EXPECT_FALSE(media_encoder_destroyed);

  dtor_run_loop.Run();
  EXPECT_TRUE(media_encoder_destroyed);
}

TEST_F(VideoEncoderTest, MediaEncoderDeletedAsynchronouslyOnReconfigure) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);
  ASSERT_FALSE(es.HadException());

  base::RunLoop dtor_run_loop;
  auto first_encoder = std::make_unique<media::MockVideoEncoder>();
  auto* first_mock = first_encoder.get();
  bool first_destroyed = false;
  EXPECT_CALL(*first_mock, Dtor()).WillOnce([&] {
    first_destroyed = true;
    dtor_run_loop.Quit();
  });
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(Return(ByMove(
          std::unique_ptr<media::VideoEncoder>(std::move(first_encoder)))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(
          ByMove(std::make_unique<media::MockVideoEncoderMetricsProvider>())));
  EXPECT_CALL(*first_mock, Initialize(_, _, _, _, _))
      .WillOnce(WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
        std::move(done_cb).Run(media::EncoderStatus::Codes::kOk);
      }));

  auto* config = CreateConfig();
  config->setHardwareAcceleration(V8HardwarePreference::Enum::kPreferSoftware);
  encoder->configure(config, es);
  ASSERT_FALSE(es.HadException());

  // Reconfiguring with a different codec flushes the old encoder and creates a
  // new one synchronously from the flush callback when kPreferSoftware is set.
  media::VideoEncoder::EncoderStatusCB saved_flush_cb;
  EXPECT_CALL(*first_mock, Flush(_))
      .WillOnce([&](media::VideoEncoder::EncoderStatusCB done_cb) {
        saved_flush_cb = std::move(done_cb);
      });

  auto second_encoder = std::make_unique<media::MockVideoEncoder>();
  auto* second_mock = second_encoder.get();
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(Return(ByMove(
          std::unique_ptr<media::VideoEncoder>(std::move(second_encoder)))));
  EXPECT_CALL(*second_mock, Initialize(_, _, _, _, _))
      .WillOnce(WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
        std::move(done_cb).Run(media::EncoderStatus::Codes::kOk);
      }));

  auto* new_config = CreateConfig();
  new_config->setCodec("vp09.00.10.08");
  new_config->setHardwareAcceleration(
      V8HardwarePreference::Enum::kPreferSoftware);
  encoder->configure(new_config, es);
  ASSERT_FALSE(es.HadException());
  ASSERT_TRUE(saved_flush_cb);

  // Running the flush callback must not synchronously destroy the old encoder.
  std::move(saved_flush_cb).Run(media::EncoderStatus::Codes::kOk);
  EXPECT_FALSE(first_destroyed);

  dtor_run_loop.Run();
  EXPECT_TRUE(first_destroyed);
}

TEST_F(VideoEncoderTest, ContextDestroyedBeforeCreation) {
  {
    V8TestingScope v8_scope;
    auto& es = v8_scope.GetExceptionState();
    auto* script_state = v8_scope.GetScriptState();

    MockFunctionScope mock_function(script_state);
    auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                            mock_function.ExpectNoCall());

    v8_scope.GetWindow().FrameDestroyed();

    auto* encoder = VideoEncoder::Create(script_state, init, es);
    EXPECT_EQ(nullptr, encoder);
    EXPECT_TRUE(es.HadException());
    EXPECT_EQ(DOMExceptionCode::kOperationError, es.CodeAs<DOMExceptionCode>());
  }
  ThreadState::Current()->CollectAllGarbageForTesting();
}

TEST_F(VideoEncoderTest, CloseWhileFrozenDeletesMediaEncoder) {
  V8TestingScope v8_scope;
  auto& es = v8_scope.GetExceptionState();
  auto* script_state = v8_scope.GetScriptState();

  MockFunctionScope mock_function(script_state);
  auto* init = CreateInit(script_state, mock_function.ExpectNoCall(),
                          mock_function.ExpectNoCall());
  auto* encoder = CreateMockEncoder(script_state, init, es);
  ASSERT_FALSE(es.HadException());

  auto media_encoder = std::make_unique<media::MockVideoEncoder>();
  media::MockVideoEncoder* raw_encoder = media_encoder.get();
  base::test::TestFuture<void> destroyed;
  EXPECT_CALL(*raw_encoder, Dtor())
      .WillOnce(
          [cb = destroyed.GetCallback()]() mutable { std::move(cb).Run(); });
  EXPECT_CALL(*encoder, CreateMediaVideoEncoder(_, _, _))
      .WillOnce(Return(ByMove(
          std::unique_ptr<media::VideoEncoder>(std::move(media_encoder)))));
  EXPECT_CALL(*encoder, CreateVideoEncoderMetricsProvider())
      .WillOnce(Return(
          ByMove(std::make_unique<media::MockVideoEncoderMetricsProvider>())));
  EXPECT_CALL(*raw_encoder, Initialize(_, _, _, _, _))
      .WillOnce(WithArgs<4>([](media::VideoEncoder::EncoderStatusCB done_cb) {
        scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
            FROM_HERE, blink::BindOnce(std::move(done_cb),
                                       media::EncoderStatus::Codes::kOk));
      }));
  encoder->configure(CreateConfig(), es);
  ASSERT_FALSE(es.HadException());
  test::RunPendingTasks();

  v8_scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  v8_scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
  ASSERT_TRUE(v8_scope.GetExecutionContext()->IsContextFrozenOrPaused());

  encoder->close(es);
  ASSERT_FALSE(es.HadException());

  EXPECT_TRUE(destroyed.Wait());

  v8_scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
  v8_scope.GetPage().GetPageScheduler()->SetPageVisible(true);
}
}  // namespace

}  // namespace blink
