// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/android/media_codec_video_decoder.h"

#include <android/hardware_buffer.h>

#include <optional>
#include <string>
#include <utility>

#include "base/android/android_info.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_hardware_buffer_handle.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/types/expected.h"
#include "gpu/command_buffer/service/image_reader_gl_owner.h"
#include "gpu/command_buffer/service/mock_texture_owner.h"
#include "gpu/command_buffer/service/ref_counted_lock_for_test.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_preferences.h"
#include "media/base/android/media_codec_bridge.h"
#include "media/base/android/media_codec_bridge_impl.h"
#include "media/base/android/media_codec_util.h"
#include "media/base/android/mock_android_overlay.h"
#include "media/base/android/mock_media_codec_bridge.h"
#include "media/base/android/mock_media_crypto_context.h"
#include "media/base/async_destroy_video_decoder.h"
#include "media/base/decoder_buffer.h"
#include "media/base/media_switches.h"
#include "media/base/media_util.h"
#include "media/base/mock_media_log.h"
#include "media/base/overlay_info.h"
#include "media/base/supported_video_decoder_config.h"
#include "media/base/test_helpers.h"
#include "media/base/video_codecs.h"
#include "media/base/video_frame.h"
#include "media/gpu/android/android_video_surface_chooser_impl.h"
#include "media/gpu/android/fake_codec_allocator.h"
#include "media/gpu/android/mock_android_video_surface_chooser.h"
#include "media/gpu/android/mock_device_info.h"
#include "media/gpu/android/output_frame_metrics.h"
#include "media/gpu/android/output_frame_test_utils.h"
#include "media/gpu/android/video_accelerator_util.h"
#include "media/gpu/android/video_frame_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

using base::test::RunCallback;
using testing::_;
using testing::AnyNumber;
using testing::DoAll;
using testing::HasSubstr;
using testing::NiceMock;
using testing::NotNull;
using testing::Return;
using testing::ReturnRef;
using testing::SaveArg;
using testing::SetArgPointee;

namespace media {
namespace {

void OutputCb(scoped_refptr<VideoFrame>* output,
              scoped_refptr<VideoFrame> frame) {
  *output = std::move(frame);
}

struct ColorSpaceHdrMetadataParams {
  VideoColorSpace config_color_space;
  gfx::HDRMetadata config_hdr_metadata;
  MediaFormatColorSpace buffer_color_space;
  gfx::ColorSpace expected_color_space;
  gfx::HDRMetadata expected_hdr_metadata;
};

std::unique_ptr<AndroidOverlay> CreateAndroidOverlayCb(
    const base::UnguessableToken&,
    AndroidOverlayConfig) {
  return nullptr;
}

// Tests require the presence of a software AV1 decoder, which isn't required
// by Android at this time.
bool HasAv1Decoder() {
  for (const auto& info : GetDecoderInfoCache()) {
    if (info.profile >= AV1PROFILE_MIN && info.profile <= AV1PROFILE_MAX) {
      return true;
    }
  }

  return false;
}

class FakeCdmContextRef final : public CdmContextRef {
 public:
  FakeCdmContextRef(bool* destroyed, base::OnceClosure on_destroyed)
      : destroyed_(destroyed), on_destroyed_(std::move(on_destroyed)) {}
  ~FakeCdmContextRef() override {
    *destroyed_ = true;
    std::move(on_destroyed_).Run();
  }
  CdmContext* GetCdmContext() override { return nullptr; }

 private:
  raw_ptr<bool> destroyed_;
  base::OnceClosure on_destroyed_;
};

constexpr char kOutputFrameEligibilityHistogram[] =
    "Media.Android.MediaCodec.OutputFrame.Eligibility";

MediaCodecDecoderInfo MakeDecoderInfo(
    VideoCodecProfile profile,
    bool is_software_codec,
    SecureCodecCapability secure_codec_capability,
    std::string name) {
  MediaCodecDecoderInfo info;
  info.profile = profile;
  info.level = kNoVideoCodecLevel;
  info.coded_size_min = gfx::Size(64, 64);
  info.coded_size_max = gfx::Size(1920, 1080);
  info.is_software_codec = is_software_codec;
  info.secure_codec_capability = secure_codec_capability;
  info.name = std::move(name);
  return info;
}

using OutputFrameResult =
    base::expected<base::android::ScopedHardwareBufferHandle,
                   OutputFrameStatus>;

std::string OutputFrameStatusHistogram(VideoCodec codec) {
  return base::StrCat({"Media.Android.MediaCodec.OutputFrame.Status.",
                       GetCodecNameForUMA(codec)});
}

auto DequeueNonEmptyBuffer(int index) {
  return DoAll(SetArgPointee<1>(index), SetArgPointee<3>(size_t{1}),
               SetArgPointee<5>(false), Return(MediaCodecResult::Codes::kOk));
}

}  // namespace

class MockVideoFrameFactory : public VideoFrameFactory {
 public:
  MOCK_METHOD2(Initialize, void(OverlayMode overlay_mode, InitCB init_cb));
  MOCK_METHOD1(MockSetSurfaceBundle, void(scoped_refptr<CodecSurfaceBundle>));
  MOCK_METHOD7(
      MockCreateVideoFrame,
      void(CodecOutputBuffer* raw_output_buffer,
           scoped_refptr<gpu::TextureOwner> texture_owner,
           base::TimeDelta timestamp,
           gfx::Size natural_size,
           const gfx::ColorSpace& color_space,
           const gfx::HDRMetadata& hdr_metadata,
           PromotionHintAggregator::NotifyPromotionHintCB promotion_hint_cb));
  MOCK_METHOD1(MockRunAfterPendingVideoFrames,
               void(base::OnceClosure* closure));
  MOCK_METHOD0(CancelPendingCallbacks, void());
  MOCK_CONST_METHOD0(IsStalled, bool());

  void SetSurfaceBundle(
      scoped_refptr<CodecSurfaceBundle> surface_bundle) override {
    MockSetSurfaceBundle(surface_bundle);
    if (!surface_bundle) {
      texture_owner_ = nullptr;
    } else {
      texture_owner_ = surface_bundle->overlay()
                           ? nullptr
                           : surface_bundle->codec_buffer_wait_coordinator()
                                 ->texture_owner();
    }
  }

  void CreateVideoFrame(
      std::unique_ptr<CodecOutputBuffer> output_buffer,
      base::TimeDelta timestamp,
      gfx::Size natural_size,
      const gfx::ColorSpace& color_space,
      const gfx::HDRMetadata& hdr_metadata,
      PromotionHintAggregator::NotifyPromotionHintCB promotion_hint_cb,
      VideoFrameFactory::OnceOutputCB output_cb) override {
    MockCreateVideoFrame(output_buffer.get(), texture_owner_, timestamp,
                         natural_size, color_space, hdr_metadata,
                         promotion_hint_cb);
    last_output_buffer_ = std::move(output_buffer);
    gfx::Size frame_size = video_frame_size_override_.value_or(natural_size);
    if (frame_size.IsEmpty()) {
      frame_size = gfx::Size(10, 10);
    }
    std::move(output_cb).Run(VideoFrame::CreateBlackFrame(frame_size));
  }

  void RunAfterPendingVideoFrames(base::OnceClosure closure) override {
    last_closure_ = std::move(closure);
    MockRunAfterPendingVideoFrames(&last_closure_);
  }

  std::unique_ptr<CodecOutputBuffer> last_output_buffer_;
  scoped_refptr<gpu::TextureOwner> texture_owner_;
  base::OnceClosure last_closure_;
  std::optional<gfx::Size> video_frame_size_override_;
};

class MediaCodecVideoDecoderTest : public testing::TestWithParam<VideoCodec> {
 public:
  MediaCodecVideoDecoderTest() : codec_(GetParam()) {
    scoped_feature_list_.InitAndDisableFeature(
        kUseMediaCryptoRequiresSecureDecoderComponent);
  }

  void SetUp() override {
    uint8_t data = 0;
    fake_decoder_buffer_ = DecoderBuffer::CopyFrom(base::span_from_ref(data));
    codec_allocator_ = std::make_unique<FakeCodecAllocator>(
        base::SingleThreadTaskRunner::GetCurrentDefault());
    device_info_ = std::make_unique<NiceMock<MockDeviceInfo>>();
  }

  void TearDown() override {
    // For VP8, make MCVD skip the drain by resetting it.  Otherwise, it's hard
    // to finish the drain.
    if (mcvd_ && codec_ == VideoCodec::kVP8 &&
        codec_allocator_->most_recent_codec)
      DoReset();

    // MCVD calls DeleteSoon() on itself, so we have to run a RunLoop.
    mcvd_.reset();
    base::RunLoop().RunUntilIdle();
    SetDecoderInfoCacheForTesting(std::nullopt);
  }

  void CreateMcvd() {
    auto surface_chooser =
        std::make_unique<NiceMock<MockAndroidVideoSurfaceChooser>>();
    surface_chooser_ = surface_chooser.get();

    auto texture_owner =
        base::MakeRefCounted<NiceMock<gpu::MockTextureOwner>>();
    texture_owner_ = texture_owner.get();

    auto video_frame_factory =
        std::make_unique<NiceMock<MockVideoFrameFactory>>();
    video_frame_factory_ = video_frame_factory.get();
    // Set up VFF to pass |texture_owner_| via its InitCB.
    ON_CALL(*video_frame_factory_, Initialize(ExpectedOverlayMode(), _))
        .WillByDefault(RunCallback<1>(texture_owner));

    std::unique_ptr<MediaLog> media_log = std::move(media_log_);
    if (!media_log) {
      media_log = std::make_unique<NullMediaLog>();
    }
    auto* mcvd = new MediaCodecVideoDecoder(
        gpu_preferences_, is_surface_control_enabled_, std::move(media_log),
        device_info_.get(), codec_allocator_.get(), std::move(surface_chooser),
        base::BindRepeating(&CreateAndroidOverlayCb),
        base::BindRepeating(&MediaCodecVideoDecoderTest::RequestOverlayInfoCb,
                            base::Unretained(this)),
        std::move(video_frame_factory),
        features::NeedThreadSafeAndroidMedia()
            ? base::MakeRefCounted<gpu::RefCountedLockForTest>()
            : nullptr);
    mcvd_ = std::make_unique<AsyncDestroyVideoDecoder<MediaCodecVideoDecoder>>(
        base::WrapUnique(mcvd));
    mcvd_raw_ = mcvd;
  }

  VideoFrameFactory::OverlayMode ExpectedOverlayMode() const {
    if (is_surface_control_enabled_) {
      return require_secure_video_decoder_
                 ? VideoFrameFactory::OverlayMode::kSurfaceControlSecure
                 : VideoFrameFactory::OverlayMode::kSurfaceControlInsecure;
    }
    return VideoFrameFactory::OverlayMode::kRequestPromotionHints;
  }

  void CreateCdm(bool has_media_crypto_context,
                 bool require_secure_video_decoder) {
    cdm_ = std::make_unique<MockMediaCryptoContext>(has_media_crypto_context);
    require_secure_video_decoder_ = require_secure_video_decoder;

    // We need to send an object as the media crypto, but MCVD shouldn't
    // use it for anything.  Just send in some random java object, so that
    // it's not null.
    JNIEnv* env = jni_zero::AttachCurrentThread();
    media_crypto_ = jni_zero::ScopedJavaGlobalRef<jobject>(
        base::android::ConvertUTF8ToJavaString(env, "crypto"));
  }

  // Just call Initialize(). MCVD will be waiting for a call to Decode() before
  // continuining initialization.
  bool Initialize(VideoDecoderConfig config) {
    if (!mcvd_)
      CreateMcvd();
    bool result = false;
    auto init_cb = [](bool* result_out, DecoderStatus result) {
      *result_out = result.is_ok();
    };
    mcvd_->Initialize(
        config, false, cdm_.get(), base::BindOnce(init_cb, &result),
        base::BindRepeating(&OutputCb, &most_recent_frame_), base::DoNothing());
    base::RunLoop().RunUntilIdle();

    // If there is a CDM available, then we expect that MCVD will be waiting
    // for the media crypto object.
    if (cdm_ && cdm_->media_crypto_ready_cb_) {
      std::move(cdm_->media_crypto_ready_cb_)
          .Run(media_crypto_, require_secure_video_decoder_);
      // The callback is consumed, mark that we ran it so tests can verify.
      cdm_->ran_media_crypto_ready_cb_ = true;
      base::RunLoop().RunUntilIdle();
    }
    return result;
  }

  // Call Initialize() and Decode() to start lazy init. MCVD will be waiting for
  // a codec and have one decode pending.
  MockAndroidOverlay* InitializeWithOverlay_OneDecodePending(
      VideoDecoderConfig config) {
    if (!Initialize(config)) {
      return nullptr;
    }
    mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
    OverlayInfo info;
    info.routing_token = base::UnguessableToken::CreateForTesting(1, 2);
    if (provide_overlay_info_cb_) {
      provide_overlay_info_cb_.Run(info);
    }
    auto overlay_ptr = std::make_unique<MockAndroidOverlay>();
    auto* overlay = overlay_ptr.get();

    if (java_surface_.IsEmpty()) {
      java_surface_ = gpu::ImageReaderGLOwner::CreateJaveSurfaceForTesting();
    }
    EXPECT_CALL(*overlay, GetJavaSurface())
        .WillRepeatedly(ReturnRef(java_surface_.j_surface()));

    surface_chooser_->ProvideOverlay(std::move(overlay_ptr));
    return overlay;
  }

  // Call Initialize() and Decode() to start lazy init. MCVD will be waiting for
  // a codec and have one decode pending.
  bool InitializeWithTextureOwner_OneDecodePending(VideoDecoderConfig config) {
    if (!Initialize(config)) {
      return false;
    }
    mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
    if (provide_overlay_info_cb_) {
      provide_overlay_info_cb_.Run(OverlayInfo());
    }
    surface_chooser_->ProvideTextureOwner();
    return true;
  }

  // Fully initializes MCVD and returns the codec it's configured with. MCVD
  // will have one decode pending.
  MockMediaCodecBridge* InitializeFully_OneDecodePending(
      VideoDecoderConfig config) {
    if (!InitializeWithTextureOwner_OneDecodePending(config)) {
      return nullptr;
    }
    codec_allocator_->most_recent_config->on_buffers_available_cb.Run();
    return codec_allocator_->ProvideMockCodecAsync();
  }

  // Provide access to MCVD's private PumpCodec() to drive the state transitions
  // that depend on queueing and dequeueing buffers. It uses |mcvd_raw_| so that
  // it can be called after |mcvd_| is reset.
  void PumpCodec() { mcvd_raw_->PumpCodec(); }

  // Start and finish a reset.
  void DoReset() {
    bool reset_complete = false;
    mcvd_->Reset(base::BindOnce(
        [](bool* reset_complete) { *reset_complete = true; }, &reset_complete));
    base::RunLoop().RunUntilIdle();
    if (!reset_complete) {
      // Note that there might be more pending decodes, and this will arrive
      // out of order.  We assume that MCVD doesn't care.
      codec_allocator_->most_recent_codec->ProduceOneOutput(
          MockMediaCodecBridge::kEos);
      PumpCodec();
      EXPECT_TRUE(reset_complete);
    }
  }

  // Enables block model and, if |enable_output|, kMediaCodecBlockModelOutput.
  // Call before Initialize(): MCVD reads the features when it is created.
  void EnableBlockModel(bool enable_output) {
    if (enable_output) {
      block_model_feature_list_.InitWithFeatures(
          {kMediaCodecBlockModel, kMediaCodecBlockModelOutput}, {});
    } else {
      block_model_feature_list_.InitWithFeatures({kMediaCodecBlockModel},
                                                 {kMediaCodecBlockModelOutput});
    }
    ON_CALL(*device_info_, SdkVersionFull())
        .WillByDefault(Return(
            base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));
  }

  // Makes CreateMcvd() give MCVD a MockMediaLog instead of a NullMediaLog.
  // CreateMcvd() moves |media_log_| into MCVD, so set all expectations on it
  // before Initialize().
  void UseMockMediaLog() {
    media_log_ = std::make_unique<NiceMock<MockMediaLog>>();
    EXPECT_CALL(*media_log_, DoAddLogRecordLogString(_)).Times(AnyNumber());
  }

  // Expects exactly one MediaCodec OutputFrame MediaLog entry with |value|.
  // Call after UseMockMediaLog().
  void ExpectOutputFrameLog(const std::string& value) {
    EXPECT_CALL(*media_log_, DoAddLogRecordLogString(HasSubstr(
                                 "\"MediaCodec OutputFrame: " + value + "\"")));
  }

  void RequestOverlayInfoCb(ProvideOverlayInfoCB provide_overlay_info_cb) {
    provide_overlay_info_cb_ = std::move(provide_overlay_info_cb);
  }

  // Helper function for color space and HDR metadata parameters tests.
  void RunColorSpaceCleanupTest(const ColorSpaceHdrMetadataParams& params) {
    VideoDecoderConfig config = TestVideoConfig::NormalWithColorSpace(
        codec_, params.config_color_space);
    config.set_hdr_metadata(params.config_hdr_metadata);

    auto* codec = InitializeFully_OneDecodePending(config);
    ASSERT_TRUE(codec);

    // This will be picked up by the kOutputFormatChanged iteration.
    codec_allocator_->next_codec_color_space = params.buffer_color_space;

    EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
        .WillOnce(Return(MediaCodecResult::Codes::kOutputFormatChanged))
        .WillOnce(Return(MediaCodecResult::Codes::kOk))
        .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));

    EXPECT_CALL(*video_frame_factory_,
                MockCreateVideoFrame(_, _, _, _, params.expected_color_space,
                                     params.expected_hdr_metadata, _));
    PumpCodec();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  // Declared after |scoped_feature_list_| so it is destroyed first.
  base::test::ScopedFeatureList block_model_feature_list_;
  const VideoCodec codec_;
  base::test::SingleThreadTaskEnvironment task_environment_;
  gl::ScopedJavaSurface java_surface_;
  scoped_refptr<DecoderBuffer> fake_decoder_buffer_;
  std::unique_ptr<MockDeviceInfo> device_info_;
  std::unique_ptr<FakeCodecAllocator> codec_allocator_;
  raw_ptr<MockAndroidVideoSurfaceChooser> surface_chooser_ = nullptr;
  raw_ptr<gpu::MockTextureOwner> texture_owner_ = nullptr;
  raw_ptr<MockVideoFrameFactory> video_frame_factory_ = nullptr;
  NiceMock<base::MockCallback<VideoDecoder::DecodeCB>> decode_cb_;
  ProvideOverlayInfoCB provide_overlay_info_cb_;
  gpu::GpuPreferences gpu_preferences_;
  // Must be set before CreateMcvd() (i.e., before the first Initialize()).
  bool is_surface_control_enabled_ = false;
  std::unique_ptr<MockMediaLog> media_log_;
  scoped_refptr<VideoFrame> most_recent_frame_;

  // This is not an actual media crypto object.
  jni_zero::ScopedJavaGlobalRef<jobject> media_crypto_;
  bool require_secure_video_decoder_ = false;

  // This must outlive |mcvd_| .
  std::unique_ptr<MockMediaCryptoContext> cdm_;

  // |mcvd_raw_| lets us call PumpCodec() even after |mcvd_| is dropped, for
  // testing the teardown path.
  raw_ptr<MediaCodecVideoDecoder> mcvd_raw_;
  std::unique_ptr<VideoDecoder> mcvd_;
};

// Tests which only work for a single codec.
class MediaCodecVideoDecoderAV1Test : public MediaCodecVideoDecoderTest {};
class MediaCodecVideoDecoderH264Test : public MediaCodecVideoDecoderTest {};
class MediaCodecVideoDecoderVp8Test : public MediaCodecVideoDecoderTest {};
class MediaCodecVideoDecoderVp9Test : public MediaCodecVideoDecoderTest {};

TEST_P(MediaCodecVideoDecoderTest, UnknownCodecIsRejected) {
  ASSERT_FALSE(Initialize(TestVideoConfig::Invalid()));
}

TEST_P(MediaCodecVideoDecoderH264Test, H264IsSupported) {
  ASSERT_TRUE(Initialize(TestVideoConfig::NormalH264()));
}

// Ensures that we always report support for low resolution encrypted content
// since Android guarantees support for these codecs.
TEST_P(MediaCodecVideoDecoderTest, SoftwareDecodersSupportEncrypted) {
  auto configs = MediaCodecVideoDecoder::GetSupportedConfigs();
  for (const auto& c : configs) {
    if (c.Matches(TestVideoConfig::NormalEncrypted(GetParam()))) {
      return;
    }
  }
  FAIL() << "No encrypted config found for " << GetCodecName(GetParam());
}

TEST_P(MediaCodecVideoDecoderAV1Test, Av1IsSupported) {
  if (!HasAv1Decoder()) {
    return;
  }
  ASSERT_TRUE(Initialize(TestVideoConfig::Normal(VideoCodec::kAV1)));
}

TEST_P(MediaCodecVideoDecoderTest, InitializeDoesntInitSurfaceOrCodec) {
  CreateMcvd();
  EXPECT_CALL(*video_frame_factory_, Initialize(ExpectedOverlayMode(), _))
      .Times(0);
  EXPECT_CALL(*surface_chooser_, MockUpdateState()).Times(0);
  EXPECT_CALL(*codec_allocator_, MockCreateMediaCodecAsync()).Times(0);
  Initialize(TestVideoConfig::Large(codec_));
}

TEST_P(MediaCodecVideoDecoderTest, FirstDecodeTriggersFrameFactoryInit) {
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  EXPECT_CALL(*video_frame_factory_, Initialize(ExpectedOverlayMode(), _));
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
}

TEST_P(MediaCodecVideoDecoderTest,
       FirstDecodeTriggersOverlayInfoRequestIfSupported) {
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  // Requesting overlay info sets this cb.
  ASSERT_FALSE(provide_overlay_info_cb_);
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  ASSERT_TRUE(provide_overlay_info_cb_);
}

TEST_P(MediaCodecVideoDecoderTest,
       OverlayInfoIsNotRequestedIfThreadedTextureMailboxesEnabled) {
  gpu_preferences_.enable_threaded_texture_mailboxes = true;
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  ASSERT_FALSE(provide_overlay_info_cb_);
}

TEST_P(MediaCodecVideoDecoderTest, OverlayInfoDuringInitUpdatesSurfaceChooser) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  EXPECT_CALL(*surface_chooser_, MockUpdateState());
  provide_overlay_info_cb_.Run(OverlayInfo());
}

TEST_P(MediaCodecVideoDecoderTest, CodecIsCreatedAfterSurfaceChosen) {
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  provide_overlay_info_cb_.Run(OverlayInfo());
  EXPECT_CALL(*codec_allocator_, MockCreateMediaCodecAsync());
  surface_chooser_->ProvideTextureOwner();
}

// Without SurfaceControl, the surface choice depends on OverlayInfo, so MCVD
// must wait for the first one before choosing a surface or creating a codec.
TEST_P(MediaCodecVideoDecoderTest,
       CodecCreationWaitsForOverlayInfoWithoutSurfaceControl) {
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  EXPECT_CALL(*surface_chooser_, MockUpdateState()).Times(0);
  EXPECT_CALL(*codec_allocator_, MockCreateMediaCodecAsync()).Times(0);
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  EXPECT_TRUE(provide_overlay_info_cb_);
}

// With SurfaceControl, the chooser always picks TextureOwner, so MCVD should
// skip requesting OverlayInfo and create the codec immediately.
TEST_P(MediaCodecVideoDecoderTest,
       CodecCreationDoesNotWaitForOverlayInfoWithSurfaceControl) {
  is_surface_control_enabled_ = true;
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  EXPECT_CALL(*surface_chooser_, MockUpdateState()).WillOnce([this]() {
    surface_chooser_->ProvideTextureOwner();
  });
  EXPECT_CALL(*codec_allocator_, MockCreateMediaCodecAsync());
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  EXPECT_FALSE(provide_overlay_info_cb_);
  EXPECT_TRUE(surface_chooser_->current_state_.always_use_texture_owner);
}

// Same as above for L1: with SurfaceControl, the required secure surface is a
// secure TextureOwner (ImageReader), so there is no need to request or wait
// for OverlayInfo either.
TEST_P(MediaCodecVideoDecoderTest,
       L1CodecCreationDoesNotWaitForOverlayInfoWithSurfaceControl) {
  is_surface_control_enabled_ = true;
  CreateCdm(true, true);
  ASSERT_TRUE(Initialize(TestVideoConfig::NormalEncrypted(codec_)));
  EXPECT_CALL(
      *video_frame_factory_,
      Initialize(VideoFrameFactory::OverlayMode::kSurfaceControlSecure, _));
  EXPECT_CALL(*surface_chooser_, MockUpdateState()).WillOnce([this]() {
    surface_chooser_->ProvideTextureOwner();
  });
  EXPECT_CALL(*codec_allocator_, MockCreateMediaCodecAsync());
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  EXPECT_FALSE(provide_overlay_info_cb_);
  EXPECT_TRUE(surface_chooser_->current_state_.is_secure);
  EXPECT_TRUE(surface_chooser_->current_state_.is_required);
  EXPECT_TRUE(surface_chooser_->current_state_.always_use_texture_owner);
  ASSERT_TRUE(codec_allocator_->most_recent_config);
  EXPECT_EQ(codec_allocator_->most_recent_config->codec_type,
            CodecType::kSecure);
}

TEST_P(MediaCodecVideoDecoderTest, FrameFactoryInitFailureIsAnError) {
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  ON_CALL(*video_frame_factory_, Initialize(ExpectedOverlayMode(), _))
      .WillByDefault(RunCallback<1>(nullptr));
  EXPECT_CALL(decode_cb_, Run(IsDecodeErrorStatus())).Times(1);
  EXPECT_CALL(*surface_chooser_, MockUpdateState()).Times(0);
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
}

TEST_P(MediaCodecVideoDecoderTest, CodecCreationFailureIsAnError) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  EXPECT_CALL(decode_cb_, Run(IsDecodeErrorStatus())).Times(2);
  // Failing to create a codec should put MCVD into an error state.
  codec_allocator_->ProvideNullCodecAsync();
}

TEST_P(MediaCodecVideoDecoderTest, CodecFailuresAreAnError) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  EXPECT_CALL(*codec, DequeueInputBuffer(_, _))
      .WillOnce(Return(MediaCodecResult::Codes::kError));
  EXPECT_CALL(decode_cb_, Run(IsDecodeErrorStatus()));
  PumpCodec();
}

TEST_P(MediaCodecVideoDecoderTest, MismatchedSubsamplesIsAnError) {
  Initialize(TestVideoConfig::Large(codec_));
  EXPECT_CALL(decode_cb_, Run(HasStatusCode(DecoderStatus::Codes::kFailed)));
  mcvd_->Decode(CreateMismatchedBufferForTest(), decode_cb_.Get());
}

TEST_P(MediaCodecVideoDecoderTest, AfterInitCompletesTheCodecIsPolled) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  // Run a RunLoop until the first time the codec is polled for an available
  // input buffer.
  base::RunLoop loop;
  EXPECT_CALL(*codec, DequeueInputBuffer(_, _)).WillOnce([&loop]() {
    loop.Quit();
    return MediaCodecResult::Codes::kTryAgainLater;
  });
  loop.Run();
}

TEST_P(MediaCodecVideoDecoderTest, CodecIsReleasedOnDestruction) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(codec));
}

TEST_P(MediaCodecVideoDecoderTest, SurfaceChooserIsUpdatedOnOverlayChanges) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));

  EXPECT_CALL(*surface_chooser_, MockReplaceOverlayFactory(_)).Times(2);
  OverlayInfo info;
  info.routing_token = base::UnguessableToken::CreateForTesting(1, 2);
  provide_overlay_info_cb_.Run(info);
  ASSERT_TRUE(surface_chooser_->factory_);
  info.routing_token = base::UnguessableToken::CreateForTesting(3, 4);
  provide_overlay_info_cb_.Run(info);
  ASSERT_TRUE(surface_chooser_->factory_);
}

TEST_P(MediaCodecVideoDecoderTest, OverlayInfoUpdatesAreIgnoredInStateError) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  // Enter the error state.
  codec_allocator_->ProvideNullCodecAsync();

  EXPECT_CALL(*surface_chooser_, MockUpdateState()).Times(0);
  OverlayInfo info;
  info.routing_token = base::UnguessableToken::CreateForTesting(1, 2);
  provide_overlay_info_cb_.Run(info);
}

TEST_P(MediaCodecVideoDecoderTest, DuplicateOverlayInfoUpdatesAreIgnored) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));

  // The second overlay info update should be ignored.
  EXPECT_CALL(*surface_chooser_, MockReplaceOverlayFactory(_)).Times(1);
  OverlayInfo info;
  info.routing_token = base::UnguessableToken::CreateForTesting(1, 2);
  provide_overlay_info_cb_.Run(info);
  provide_overlay_info_cb_.Run(info);
}

TEST_P(MediaCodecVideoDecoderTest, CodecIsCreatedWithChosenOverlay) {
  EXPECT_CALL(*codec_allocator_, MockCreateMediaCodecAsync());
  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_)));
  EXPECT_TRUE(jni_zero::AttachCurrentThread()->IsSameObject(
      java_surface_.j_surface().obj(),
      codec_allocator_->most_recent_config->surface.obj()));
}



TEST_P(MediaCodecVideoDecoderTest, SurfaceChangedWhileCodecCreationPending) {
  auto* overlay =
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(overlay);
  overlay->OnSurfaceDestroyed();
  auto codec = std::make_unique<NiceMock<MockMediaCodecBridge>>();

  // SetSurface() is called as soon as the codec is created to switch away from
  // the destroyed surface.
  EXPECT_CALL(*codec, SetSurface(_)).WillOnce(Return(true));
  codec_allocator_->ProvideMockCodecAsync(std::move(codec));
}

TEST_P(MediaCodecVideoDecoderTest, SurfaceDestroyedDoesSyncSurfaceTransition) {
  auto* overlay =
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(overlay);
  auto* codec = codec_allocator_->ProvideMockCodecAsync();

  // MCVD must synchronously switch the codec's surface (to surface
  // texture), and delete the overlay.
  EXPECT_CALL(*codec, SetSurface(_)).WillOnce(Return(true));
  auto observer = overlay->CreateDestructionObserver();
  observer->ExpectDestruction();
  overlay->OnSurfaceDestroyed();
}



TEST_P(MediaCodecVideoDecoderTest, PumpCodecPerformsPendingSurfaceTransitions) {
  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_)));
  auto* codec = codec_allocator_->ProvideMockCodecAsync();

  // Set a pending surface transition and then call PumpCodec().
  surface_chooser_->ProvideTextureOwner();
  EXPECT_CALL(*codec, SetSurface(_)).WillOnce(Return(true));
  PumpCodec();
}

TEST_P(MediaCodecVideoDecoderTest,
       SetSurfaceFailureReleasesTheCodecAndSignalsError) {
  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_)));
  auto* codec = codec_allocator_->ProvideMockCodecAsync();

  surface_chooser_->ProvideTextureOwner();
  EXPECT_CALL(*codec, SetSurface(_)).WillOnce(Return(false));
  EXPECT_CALL(decode_cb_, Run(IsDecodeErrorStatus())).Times(2);
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(codec));
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  // Verify expectations before we delete the MCVD.
  testing::Mock::VerifyAndClearExpectations(codec_allocator_.get());
}

TEST_P(MediaCodecVideoDecoderTest, SurfaceTransitionsCanBeCanceled) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  auto* codec = codec_allocator_->ProvideMockCodecAsync();

  // Set a pending transition to an overlay, and then back to a texture owner.
  // They should cancel each other out and leave the codec as-is.
  EXPECT_CALL(*codec, SetSurface(_)).Times(0);
  auto overlay = std::make_unique<MockAndroidOverlay>();
  auto observer = overlay->CreateDestructionObserver();
  surface_chooser_->ProvideOverlay(std::move(overlay));

  // Switching back to texture owner should delete the pending overlay.
  observer->ExpectDestruction();
  surface_chooser_->ProvideTextureOwner();
  observer.reset();

  // Verify that Decode() does not transition the surface
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
}

TEST_P(MediaCodecVideoDecoderTest, TransitionToSameSurfaceIsIgnored) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  auto* codec = codec_allocator_->ProvideMockCodecAsync();
  EXPECT_CALL(*codec, SetSurface(_)).Times(0);
  surface_chooser_->ProvideTextureOwner();
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
}

TEST_P(MediaCodecVideoDecoderTest,
       ResetBeforeCodecInitializedSucceedsImmediately) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  base::MockCallback<base::OnceClosure> reset_cb;
  EXPECT_CALL(reset_cb, Run());
  mcvd_->Reset(reset_cb.Get());
  testing::Mock::VerifyAndClearExpectations(&reset_cb);
}

TEST_P(MediaCodecVideoDecoderTest, ResetAbortsPendingDecodes) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  EXPECT_CALL(decode_cb_, Run(HasStatusCode(DecoderStatus::Codes::kAborted)));
  DoReset();
  testing::Mock::VerifyAndClearExpectations(&decode_cb_);
}

TEST_P(MediaCodecVideoDecoderTest, ResetAbortsPendingEosDecode) {
  // EOS is treated differently by MCVD. This verifies that it's also aborted.
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  base::MockCallback<VideoDecoder::DecodeCB> eos_decode_cb;
  mcvd_->Decode(DecoderBuffer::CreateEOSBuffer(), eos_decode_cb.Get());

  // Accept the two pending decodes.
  codec->AcceptOneInput();
  PumpCodec();
  codec->AcceptOneInput(MockMediaCodecBridge::kEos);
  PumpCodec();

  EXPECT_CALL(eos_decode_cb,
              Run(HasStatusCode(DecoderStatus::Codes::kAborted)));
  DoReset();
  // Should be run before |mcvd_| is destroyed.
  testing::Mock::VerifyAndClearExpectations(&eos_decode_cb);
}

TEST_P(MediaCodecVideoDecoderTest, ResetDoesNotFlushAnAlreadyFlushedCodec) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  // The codec is still in the flushed state so Reset() doesn't need to flush.
  EXPECT_CALL(*codec, Flush()).Times(0);
  base::MockCallback<base::OnceClosure> reset_cb;
  EXPECT_CALL(reset_cb, Run());
  mcvd_->Reset(reset_cb.Get());
  testing::Mock::VerifyAndClearExpectations(&decode_cb_);
}

TEST_P(MediaCodecVideoDecoderTest, ResetDoesNotDrainCodecs) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  // Accept the first decode to transition out of the flushed state.
  codec->AcceptOneInput();
  PumpCodec();

  // The reset should complete immediately because the no codec needs draining
  // anymore. We don't expect a call to Flush on the codec since it will be
  // deferred until the first decode after the reset.
  base::MockCallback<base::OnceClosure> reset_cb;
  EXPECT_CALL(reset_cb, Run());
  mcvd_->Reset(reset_cb.Get());
  // The reset should complete before destroying the codec.
  testing::Mock::VerifyAndClearExpectations(&reset_cb);
}

TEST_P(MediaCodecVideoDecoderTest, ElidedEOSForConfigChange) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  mcvd_->Decode(DecoderBuffer::CreateEOSBuffer(TestVideoConfig::Normal(codec_)),
                decode_cb_.Get());

  // Produce one output that VFF will hold onto.
  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  PumpCodec();

  // Skip draining the codec.
  EXPECT_CALL(*codec, Flush()).Times(0);
  PumpCodec();

  // Create a pending decode. The codec should still not be flushed because
  // there is an unrendered output buffer.
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  PumpCodec();

  // Unlike the normal EOS path, releasing the output shouldn't cause a flush.
  video_frame_factory_->last_output_buffer_.reset();
  EXPECT_CALL(*codec, Flush()).Times(0);
  PumpCodec();
}

TEST_P(MediaCodecVideoDecoderTest, ElidedEOSSkippedForCodecChange) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  auto different_codec =
      codec_ == VideoCodec::kAV1 ? VideoCodec::kVP9 : VideoCodec::kAV1;
  mcvd_->Decode(
      DecoderBuffer::CreateEOSBuffer(TestVideoConfig::Normal(different_codec)),
      decode_cb_.Get());

  // Produce one output that VFF will hold onto.
  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  PumpCodec();

  // Drain the codec.
  EXPECT_CALL(*codec, Flush()).Times(0);
  codec->AcceptOneInput(MockMediaCodecBridge::kEos);
  codec->ProduceOneOutput(MockMediaCodecBridge::kEos);
  PumpCodec();

  // Create a pending decode. The codec should still not be flushed because
  // there is an unrendered output buffer.
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  PumpCodec();

  // Releasing the output buffer should now trigger a flush.
  video_frame_factory_->last_output_buffer_.reset();
  EXPECT_CALL(*codec, Flush());
  PumpCodec();
}

TEST_P(MediaCodecVideoDecoderTest, CodecFlushIsDeferredAfterDraining) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  mcvd_->Decode(DecoderBuffer::CreateEOSBuffer(), decode_cb_.Get());

  // Produce one output that VFF will hold onto.
  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  PumpCodec();

  // Drain the codec.
  EXPECT_CALL(*codec, Flush()).Times(0);
  codec->AcceptOneInput(MockMediaCodecBridge::kEos);
  codec->ProduceOneOutput(MockMediaCodecBridge::kEos);
  PumpCodec();

  // Create a pending decode. The codec should still not be flushed because
  // there is an unrendered output buffer.
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  PumpCodec();

  // Releasing the output buffer should now trigger a flush.
  video_frame_factory_->last_output_buffer_.reset();
  EXPECT_CALL(*codec, Flush());
  PumpCodec();
}

TEST_P(MediaCodecVideoDecoderTest, EosDecodeCbIsRunAfterEosIsDequeued) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  codec->AcceptOneInput();
  PumpCodec();

  base::MockCallback<VideoDecoder::DecodeCB> eos_decode_cb;
  EXPECT_CALL(eos_decode_cb, Run(_)).Times(0);
  mcvd_->Decode(DecoderBuffer::CreateEOSBuffer(), eos_decode_cb.Get());
  codec->AcceptOneInput(MockMediaCodecBridge::kEos);
  PumpCodec();

  // On dequeueing EOS, MCVD will post a closure to run eos_decode_cb after
  // pending video frames.
  EXPECT_CALL(*video_frame_factory_, MockRunAfterPendingVideoFrames(_));
  codec->ProduceOneOutput(MockMediaCodecBridge::kEos);
  PumpCodec();

  EXPECT_CALL(eos_decode_cb, Run(IsOkStatus()));
  std::move(video_frame_factory_->last_closure_).Run();
}

TEST_P(MediaCodecVideoDecoderTest, TeardownInvalidatesCodecCreationWeakPtr) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  mcvd_.reset();
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(NotNull()));
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());
}

TEST_P(MediaCodecVideoDecoderTest,
       TeardownInvalidatesCodecCreationWeakPtrButDoesNotCallReleaseMediaCodec) {
  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  mcvd_.reset();

  // A null codec should not be released via ReleaseMediaCodec().
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(_)).Times(0);
  codec_allocator_->ProvideNullCodecAsync();
}

TEST_P(MediaCodecVideoDecoderTest, TeardownDoesNotDrainFlushedCodecs) {
  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));
  // Since we assert that MCVD is destructed by default, this test verifies that
  // MCVD is destructed without requiring the codec to output an EOS buffer.
  ASSERT_TRUE(codec_allocator_->most_recent_codec->IsDrained());
}

TEST_P(MediaCodecVideoDecoderTest, TeardownDoesNotDrainCodecs) {
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);
  // Accept the first decode to transition out of the flushed state.
  codec->AcceptOneInput();
  PumpCodec();
  // Since we assert that MCVD is destructed by default, this test verifies that
  // MCVD is destructed without requiring the codec to output an EOS buffer.
}

TEST_P(MediaCodecVideoDecoderTest, CdmInitializationWorksForL3) {
  // Make sure that MCVD uses the cdm, and sends it along to the codec.
  CreateCdm(true, false);
  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));
  ASSERT_TRUE(!!cdm_->ran_media_crypto_ready_cb_);
  ASSERT_EQ(surface_chooser_->current_state_.is_secure, true);
  ASSERT_EQ(surface_chooser_->current_state_.is_required, false);
  ASSERT_EQ(codec_allocator_->most_recent_config->codec_type, CodecType::kAny);
  // We can't check for equality safely, but verify that something was provided.
  ASSERT_TRUE(codec_allocator_->most_recent_config->media_crypto);
}

TEST_P(MediaCodecVideoDecoderTest,
       EncryptedStreamReleasesCodecSynchronouslyOnDestroy) {
  CreateCdm(true, false);
  codec_allocator_->hold_codec_released_cb = true;
  bool cdm_ref_destroyed = false;
  base::RunLoop cdm_ref_destroyed_loop;
  EXPECT_CALL(*cdm_, GetCdmContextRef()).WillOnce([&]() {
    return std::make_unique<FakeCdmContextRef>(
        &cdm_ref_destroyed, cdm_ref_destroyed_loop.QuitClosure());
  });

  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));
  auto* codec = codec_allocator_->ProvideMockCodecAsync();
  ASSERT_TRUE(codec);

  // When a CDM is attached, DestroyAsync() must release the codec immediately
  // and keep CdmContextRef alive until the ReleaseMediaCodec callback finishes,
  // even after DeleteSoon(this) destroys MediaCodecVideoDecoder.
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(codec)).WillOnce([&]() {
    EXPECT_FALSE(cdm_ref_destroyed);
  });
  mcvd_.reset();
  testing::Mock::VerifyAndClearExpectations(codec_allocator_.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cdm_ref_destroyed);

  codec_allocator_->RunPendingCodecReleased();
  cdm_ref_destroyed_loop.Run();
  EXPECT_TRUE(cdm_ref_destroyed);
}

TEST_P(MediaCodecVideoDecoderTest,
       EncryptedStreamKeepsCdmAliveWhenDestroyedDuringCodecCreation) {
  CreateCdm(true, false);
  codec_allocator_->hold_codec_released_cb = true;
  bool cdm_ref_destroyed = false;
  base::RunLoop cdm_ref_destroyed_loop;
  EXPECT_CALL(*cdm_, GetCdmContextRef()).WillOnce([&]() {
    return std::make_unique<FakeCdmContextRef>(
        &cdm_ref_destroyed, cdm_ref_destroyed_loop.QuitClosure());
  });

  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));

  // Destroy MCVD while CreateMediaCodecAsync() is still in flight.
  mcvd_.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cdm_ref_destroyed);

  // When codec creation finishes after MCVD destruction,
  // OnCodecConfiguredInternal must release the codec and keep CdmContextRef
  // alive until release completes.
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(NotNull()));
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cdm_ref_destroyed);

  codec_allocator_->RunPendingCodecReleased();
  cdm_ref_destroyed_loop.Run();
  EXPECT_TRUE(cdm_ref_destroyed);
}

TEST_P(MediaCodecVideoDecoderTest,
       EncryptedStreamKeepsCdmAliveWhenCodecReleasedBeforeDestroy) {
  CreateCdm(true, true);
  codec_allocator_->hold_codec_released_cb = true;
  bool cdm_ref_destroyed = false;
  base::RunLoop cdm_ref_destroyed_loop;
  EXPECT_CALL(*cdm_, GetCdmContextRef()).WillOnce([&]() {
    return std::make_unique<FakeCdmContextRef>(
        &cdm_ref_destroyed, cdm_ref_destroyed_loop.QuitClosure());
  });

  auto* overlay = InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_));
  ASSERT_TRUE(overlay);
  auto* codec = codec_allocator_->ProvideMockCodecAsync();
  ASSERT_TRUE(codec);

  // Losing the secure overlay surface triggers ReleaseCodec() before
  // DestroyAsync().
  EXPECT_CALL(*codec_allocator_, MockReleaseMediaCodec(codec));
  overlay->OnSurfaceDestroyed();
  testing::Mock::VerifyAndClearExpectations(codec_allocator_.get());

  // Destroying MCVD while that ReleaseMediaCodec() is still in flight must keep
  // CdmContextRef alive until the release callback runs.
  mcvd_.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cdm_ref_destroyed);

  codec_allocator_->RunPendingCodecReleased();
  cdm_ref_destroyed_loop.Run();
  EXPECT_TRUE(cdm_ref_destroyed);
}

TEST_P(MediaCodecVideoDecoderTest, CdmInitializationWorksForL1) {
  // Make sure that MCVD uses the cdm, and sends it along to the codec.
  CreateCdm(true, true);
  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));
  ASSERT_TRUE(!!cdm_->ran_media_crypto_ready_cb_);
  ASSERT_EQ(surface_chooser_->current_state_.is_secure, true);
  ASSERT_EQ(surface_chooser_->current_state_.is_required, true);
  ASSERT_EQ(codec_allocator_->most_recent_config->codec_type,
            CodecType::kSecure);
  ASSERT_TRUE(codec_allocator_->most_recent_config->media_crypto);
}

TEST_P(MediaCodecVideoDecoderTest, CdmIsSetEvenForClearStream) {
  // Make sure that MCVD uses the cdm, and sends it along to the codec.
  CreateCdm(true, false);
  // We use the Large config, since VPx can be rejected if it's too small, in
  // favor of software decode, since this is unencrypted.
  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_)));
  ASSERT_TRUE(!!cdm_->ran_media_crypto_ready_cb_);
  ASSERT_EQ(surface_chooser_->current_state_.is_secure, true);
  ASSERT_EQ(surface_chooser_->current_state_.is_required, false);
  ASSERT_NE(codec_allocator_->most_recent_config->codec_type,
            CodecType::kSecure);
  // We can't check for equality safely, but verify that something was provided.
  ASSERT_TRUE(codec_allocator_->most_recent_config->media_crypto);
}

TEST_P(MediaCodecVideoDecoderTest, NoMediaCryptoContext_ClearStream) {
  // Make sure that MCVD initializes for clear stream when MediaCryptoContext
  // is not available.
  CreateCdm(false, false);
  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Normal(codec_)));
  ASSERT_FALSE(!!cdm_->media_crypto_ready_cb_);
  ASSERT_FALSE(!!cdm_->ran_media_crypto_ready_cb_);
  ASSERT_EQ(surface_chooser_->current_state_.is_secure, false);
  ASSERT_EQ(surface_chooser_->current_state_.is_required, false);
  ASSERT_NE(codec_allocator_->most_recent_config->codec_type,
            CodecType::kSecure);
  ASSERT_FALSE(codec_allocator_->most_recent_config->media_crypto);
}

TEST_P(MediaCodecVideoDecoderTest, NoMediaCryptoContext_EncryptedStream) {
  // Make sure that MCVD fails to initialize for encrypted stream when
  // MediaCryptoContext is not available.
  CreateCdm(false, false);
  ASSERT_FALSE(Initialize(TestVideoConfig::NormalEncrypted(codec_)));
}

TEST_P(MediaCodecVideoDecoderTest, MissingMediaCryptoFailsInit) {
  // Encrypted media that doesn't get a mediacrypto should fail to init.
  CreateCdm(true, true);
  media_crypto_ = nullptr;
  ASSERT_FALSE(Initialize(TestVideoConfig::NormalEncrypted(codec_)));
}

TEST_P(MediaCodecVideoDecoderTest, MissingCdmFailsInit) {
  // MCVD should fail init if we don't provide a cdm with an encrypted config.
  ASSERT_FALSE(Initialize(TestVideoConfig::NormalEncrypted(codec_)));
}

TEST_P(MediaCodecVideoDecoderTest, VideoFramesArePowerEfficient) {
  // MCVD should mark video frames as POWER_EFFICIENT.
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  // Produce one output.
  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  EXPECT_CALL(*video_frame_factory_, MockCreateVideoFrame(_, _, _, _, _, _, _));
  PumpCodec();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(!!most_recent_frame_);
  EXPECT_TRUE(most_recent_frame_->metadata().power_efficient);
}

TEST_P(MediaCodecVideoDecoderTest, ClearRotationMetadataOnPreRotatedFrame) {
  // MCVD should set frame transformation to kNoTransformation if pre-rotated by
  // hardware.
  VideoDecoderConfig config = TestVideoConfig::Normal(codec_);
  config.Initialize(config.codec(), config.profile(), config.alpha_mode(),
                    config.color_space_info(),
                    VideoTransformation(VIDEO_ROTATION_90), config.coded_size(),
                    config.visible_rect(), config.natural_size(),
                    config.extra_data(), config.encryption_scheme());

  auto* codec = InitializeFully_OneDecodePending(config);
  ASSERT_TRUE(codec);

  // Set the mock video frame factory to return a pre-rotated frame (swapped
  // dimensions: 240x320)
  video_frame_factory_->video_frame_size_override_ = gfx::Size(240, 320);

  // Produce one output.
  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  EXPECT_CALL(*video_frame_factory_, MockCreateVideoFrame(_, _, _, _, _, _, _));
  PumpCodec();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !!most_recent_frame_; }));

  // The frame's transformation metadata should be explicitly set to
  // kNoTransformation because its dimensions are swapped (240x320) relative to
  // the config (320x240) with 90 deg rotation.
  EXPECT_EQ(most_recent_frame_->metadata().transformation, kNoTransformation);
}

TEST_P(MediaCodecVideoDecoderTest, KeepRotationMetadataOnNonPreRotatedFrame) {
  // MCVD should NOT set frame transformation if the hardware did not pre-rotate
  // the frame.
  VideoDecoderConfig config = TestVideoConfig::Normal(codec_);
  config.Initialize(config.codec(), config.profile(), config.alpha_mode(),
                    config.color_space_info(),
                    VideoTransformation(VIDEO_ROTATION_90), config.coded_size(),
                    config.visible_rect(), config.natural_size(),
                    config.extra_data(), config.encryption_scheme());

  auto* codec = InitializeFully_OneDecodePending(config);
  ASSERT_TRUE(codec);

  // Set the mock video frame factory to return a non-pre-rotated frame
  // (original dimensions: 320x240)
  video_frame_factory_->video_frame_size_override_ = gfx::Size(320, 240);

  // Produce one output.
  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  EXPECT_CALL(*video_frame_factory_, MockCreateVideoFrame(_, _, _, _, _, _, _));
  PumpCodec();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !!most_recent_frame_; }));

  // The frame's transformation metadata should NOT be set to kNoTransformation
  // because its dimensions are NOT swapped (320x240) relative to the config
  // (320x240).
  EXPECT_NE(most_recent_frame_->metadata().transformation, kNoTransformation);
}

TEST_P(MediaCodecVideoDecoderTest, KeepRotationMetadataOnSquareFrame) {
  // A square frame looks the same whether or not the decoder rotated it, so
  // MCVD should keep the config's rotation.
  VideoDecoderConfig config = TestVideoConfig::Normal(codec_);
  constexpr gfx::Size kSquareSize(240, 240);
  config.Initialize(config.codec(), config.profile(), config.alpha_mode(),
                    config.color_space_info(),
                    VideoTransformation(VIDEO_ROTATION_270), kSquareSize,
                    gfx::Rect(kSquareSize), kSquareSize, config.extra_data(),
                    config.encryption_scheme());

  auto* codec = InitializeFully_OneDecodePending(config);
  ASSERT_TRUE(codec);

  video_frame_factory_->video_frame_size_override_ = kSquareSize;

  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  EXPECT_CALL(*video_frame_factory_, MockCreateVideoFrame(_, _, _, _, _, _, _));
  PumpCodec();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !!most_recent_frame_; }));

  EXPECT_FALSE(most_recent_frame_->metadata().transformation.has_value());
}

TEST_P(MediaCodecVideoDecoderTest, CanReadWithoutStalling) {
  InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(mcvd_);
  EXPECT_CALL(*video_frame_factory_, IsStalled()).WillOnce(Return(true));
  EXPECT_FALSE(mcvd_->CanReadWithoutStalling());
  EXPECT_CALL(*video_frame_factory_, IsStalled()).WillOnce(Return(false));
  EXPECT_TRUE(mcvd_->CanReadWithoutStalling());
}

TEST_P(MediaCodecVideoDecoderTest, ColorSpaceHdrMetadata_UseConfig) {
  ColorSpaceHdrMetadataParams p;
  // The configuration is PQ with HDR metadata.
  p.config_color_space = VideoColorSpace(
      VideoColorSpace::PrimaryID::BT2020,
      VideoColorSpace::TransferID::SMPTEST2084,
      VideoColorSpace::MatrixID::BT2020_NCL, gfx::ColorSpace::RangeID::LIMITED);
  p.config_hdr_metadata.SetCLLI(skhdr::ContentLightLevelInformation{1000, 400});
  // Leave p.buffer_color_space invalid so we fall back to the configuration.
  // Expect the configuration's color space and HDR metadata.
  p.expected_color_space = p.config_color_space.ToGfxColorSpace();
  p.expected_hdr_metadata = p.config_hdr_metadata;
  RunColorSpaceCleanupTest(p);
}

TEST_P(MediaCodecVideoDecoderTest, ColorSpaceHdrMetadata_UseConfigExact) {
  ColorSpaceHdrMetadataParams p;
  // The configuration is gamma=2.2 transfer function, which MediaFormat cannot
  // represent.
  p.config_color_space = VideoColorSpace(
      VideoColorSpace::PrimaryID::BT709, VideoColorSpace::TransferID::GAMMA22,
      VideoColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::LIMITED);
  // This will conflate all SDR spaces (gamma=2.2, sRGB, Rec709).
  p.buffer_color_space = MediaFormatColorSpace(p.config_color_space);
  // But because the buffer's MediaFormatColorSpace matched the config's
  // MediaFormatColorSpace, we will get back the original values.
  p.expected_color_space = p.config_color_space.ToGfxColorSpace();
  RunColorSpaceCleanupTest(p);
}

TEST_P(MediaCodecVideoDecoderTest, ColorSpaceHdrMetadata_TransferMismatch) {
  ColorSpaceHdrMetadataParams p;
  // The configuration is PQ with HDR metadata.
  p.config_color_space = VideoColorSpace(
      VideoColorSpace::PrimaryID::BT2020,
      VideoColorSpace::TransferID::SMPTEST2084,
      VideoColorSpace::MatrixID::BT2020_NCL, gfx::ColorSpace::RangeID::LIMITED);
  p.config_hdr_metadata.SetCLLI(skhdr::ContentLightLevelInformation{1000, 400});
  // The frame comes back as SDR.
  p.buffer_color_space = MediaFormatColorSpace::MakeRec709();
  // Expect to use the SDR color space, and expect empty HDR metadata.
  p.expected_color_space = p.buffer_color_space.ToGfxColorSpace();
  RunColorSpaceCleanupTest(p);
}

TEST_P(MediaCodecVideoDecoderH264Test, CsdIsIncludedInCodecConfig) {
  // Make sure that any CSD is included in the CodecConfig that MCVD uses to
  // allocate the codec.
  VideoDecoderConfig config = TestVideoConfig::NormalH264();

  // Csd, excluding '0 0 0 1'.
  std::vector<uint8_t> csd0 = {103, 77,  64, 30,  232, 128, 80, 23,
                               252, 184, 8,  128, 0,   0,   3,  0,
                               128, 0,   0,  30,  7,   139, 22, 137};
  std::vector<uint8_t> csd1 = {104, 235, 239, 32};
  std::vector<uint8_t> extra_data_separator = {1, 0, 4};
  std::vector<uint8_t> extra_data = {1, 77, 64, 30, 255, 225, 0, 24};
  extra_data.insert(extra_data.end(), csd0.begin(), csd0.end());
  extra_data.insert(extra_data.end(), extra_data_separator.begin(),
                    extra_data_separator.end());
  extra_data.insert(extra_data.end(), csd1.begin(), csd1.end());
  config.SetExtraData(extra_data);

  EXPECT_TRUE(InitializeFully_OneDecodePending(config));

  // Prepend the headers and check for equality.
  std::vector<uint8_t> csd_header = {0, 0, 0, 1};
  csd0.insert(csd0.begin(), csd_header.begin(), csd_header.end());
  EXPECT_EQ(csd0, codec_allocator_->most_recent_config->csd0);
  csd1.insert(csd1.begin(), csd_header.begin(), csd_header.end());
  EXPECT_EQ(csd1, codec_allocator_->most_recent_config->csd1);
}

TEST_P(MediaCodecVideoDecoderVp9Test, ColorSpaceIsIncludedInCodecConfig) {
  VideoColorSpace color_space(VideoColorSpace::PrimaryID::BT2020,
                              VideoColorSpace::TransferID::SMPTEST2084,
                              VideoColorSpace::MatrixID::BT2020_CL,
                              gfx::ColorSpace::RangeID::LIMITED);
  VideoDecoderConfig config =
      TestVideoConfig::NormalWithColorSpace(VideoCodec::kVP9, color_space);
  EXPECT_TRUE(InitializeFully_OneDecodePending(config));

  EXPECT_EQ(MediaFormatColorSpace(color_space),
            codec_allocator_->most_recent_config->container_color_space);
}

TEST_P(MediaCodecVideoDecoderVp9Test, HdrMetadataIsIncludedInCodecConfig) {
  VideoDecoderConfig config = TestVideoConfig::Normal(VideoCodec::kVP9);
  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetCLLI(skhdr::ContentLightLevelInformation{123, 456});
  hdr_metadata.SetMDCV(skhdr::MasteringDisplayColorVolume{
      .fDisplayPrimaries = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f},
      .fMaximumDisplayMasteringLuminance = 1000,
      .fMinimumDisplayMasteringLuminance = 0});

  config.set_hdr_metadata(hdr_metadata);

  EXPECT_TRUE(InitializeFully_OneDecodePending(config));

  EXPECT_EQ(hdr_metadata, codec_allocator_->most_recent_config->hdr_metadata);
}

TEST_P(MediaCodecVideoDecoderTest, BlockModelDisabledWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndDisableFeature(kMediaCodecBlockModel);
  EXPECT_CALL(*device_info_, SdkVersionFull())
      .WillRepeatedly(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));

  VideoDecoderConfig config = TestVideoConfig::Normal(codec_);
  ASSERT_TRUE(InitializeFully_OneDecodePending(config));
  EXPECT_FALSE(codec_allocator_->most_recent_config->use_block_model);
}

TEST_P(MediaCodecVideoDecoderTest, BlockModelDisabledOnEarlierSdkVersion) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(kMediaCodecBlockModel);
  EXPECT_CALL(*device_info_, SdkVersionFull())
      .WillRepeatedly(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_1));

  VideoDecoderConfig config = TestVideoConfig::Normal(codec_);
  ASSERT_TRUE(InitializeFully_OneDecodePending(config));
  EXPECT_FALSE(codec_allocator_->most_recent_config->use_block_model);
}

TEST_P(MediaCodecVideoDecoderTest, BlockModelEnabledOnSupportedVersion) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(kMediaCodecBlockModel);
  EXPECT_CALL(*device_info_, SdkVersionFull())
      .WillRepeatedly(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));

  VideoDecoderConfig config = TestVideoConfig::Normal(codec_);
  ASSERT_TRUE(InitializeFully_OneDecodePending(config));
  EXPECT_TRUE(codec_allocator_->most_recent_config->use_block_model);
}

TEST_P(MediaCodecVideoDecoderTest, BlockModelDisabledForEncryptedStream) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kMediaCodecBlockModel},
                                   {kMediaCodecBlockModelEncrypted});
  EXPECT_CALL(*device_info_, SdkVersionFull())
      .WillRepeatedly(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));

  CreateCdm(true, false);
  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));
  EXPECT_FALSE(codec_allocator_->most_recent_config->use_block_model);
}

TEST_P(MediaCodecVideoDecoderTest,
       BlockModelEnabledForEncryptedStreamWithFeature) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {kMediaCodecBlockModel, kMediaCodecBlockModelEncrypted}, {});
  EXPECT_CALL(*device_info_, SdkVersionFull())
      .WillRepeatedly(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));

  CreateCdm(true, false);
  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));
  EXPECT_TRUE(codec_allocator_->most_recent_config->use_block_model);
}

// Block model follows the MediaCrypto rather than the config, since the codec
// is kept if a clear stream turns encrypted.
TEST_P(MediaCodecVideoDecoderTest,
       BlockModelDisabledForClearStreamWithMediaCrypto) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kMediaCodecBlockModel},
                                   {kMediaCodecBlockModelEncrypted});
  EXPECT_CALL(*device_info_, SdkVersionFull())
      .WillRepeatedly(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));

  CreateCdm(true, false);
  // Use the Large config, since a small clear VPx stream can be rejected in
  // favor of software decode.
  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_)));
  ASSERT_TRUE(codec_allocator_->most_recent_config->media_crypto);
  EXPECT_FALSE(codec_allocator_->most_recent_config->use_block_model);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameEligibility_Eligible) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/true);
  is_surface_control_enabled_ = true;
  gpu_preferences_.gr_context_type = gpu::GrContextType::kVulkan;
  UseMockMediaLog();
  ExpectOutputFrameLog("eligible/GaneshVulkan");

  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kEligible, 1);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameEligibility_FeatureDisabled) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/false);
  is_surface_control_enabled_ = true;
  UseMockMediaLog();
  ExpectOutputFrameLog("off: feature_disabled");

  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kFeatureDisabled,
                                      1);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameEligibility_NoSurfaceControl) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/true);
  UseMockMediaLog();
  ExpectOutputFrameLog("off: no_surface_control");

  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kNoSurfaceControl,
                                      1);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameEligibility_SecureCodec) {
  base::HistogramTester histogram_tester;
  // Block model with a MediaCrypto requires kMediaCodecBlockModelEncrypted.
  block_model_feature_list_.InitWithFeatures(
      {kMediaCodecBlockModel, kMediaCodecBlockModelEncrypted,
       kMediaCodecBlockModelOutput},
      {});
  ON_CALL(*device_info_, SdkVersionFull())
      .WillByDefault(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));
  is_surface_control_enabled_ = true;
  CreateCdm(/*has_media_crypto_context=*/true,
            /*require_secure_video_decoder=*/true);
  UseMockMediaLog();
  ExpectOutputFrameLog("off: secure_codec");

  ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(
      TestVideoConfig::NormalEncrypted(codec_)));
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kSecureCodec, 1);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameEligibility_ThreadedTextureMailboxes) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/true);
  is_surface_control_enabled_ = true;
  gpu_preferences_.enable_threaded_texture_mailboxes = true;
  UseMockMediaLog();
  ExpectOutputFrameLog("off: threaded_texture_mailboxes");

  // With threaded texture mailboxes, MCVD doesn't ask for overlay info. It
  // creates the codec on the TextureOwner right after the first Decode().
  ASSERT_TRUE(Initialize(TestVideoConfig::Large(codec_)));
  mcvd_->Decode(fake_decoder_buffer_, decode_cb_.Get());
  ASSERT_TRUE(codec_allocator_->most_recent_config);
  codec_allocator_->most_recent_config->on_buffers_available_cb.Run();
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());

  histogram_tester.ExpectUniqueSample(
      kOutputFrameEligibilityHistogram,
      OutputFrameEligibility::kThreadedTextureMailboxes, 1);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameEligibility_NotTextureOwner) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/true);
  is_surface_control_enabled_ = true;
  UseMockMediaLog();
  ExpectOutputFrameLog("off: not_texture_owner");

  ASSERT_TRUE(
      InitializeWithOverlay_OneDecodePending(TestVideoConfig::Large(codec_)));
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kNotTextureOwner,
                                      1);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameEligibility_SoftwareCodec) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/true);
  is_surface_control_enabled_ = true;
  UseMockMediaLog();
  ExpectOutputFrameLog("off: software_codec");

  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  // FakeCodecAllocator builds the mock codec from this config, and a
  // kSoftware config gives a codec whose IsSoftwareCodec() is true.
  codec_allocator_->most_recent_config->codec_type = CodecType::kSoftware;
  codec_allocator_->most_recent_config->on_buffers_available_cb.Run();
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kSoftwareCodec,
                                      1);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameEligibility_ConfigBlockerWinsOverFeatureDisabled) {
  base::HistogramTester histogram_tester;
  EnableBlockModel(/*enable_output=*/false);
  is_surface_control_enabled_ = true;
  UseMockMediaLog();
  ExpectOutputFrameLog("off: software_codec");

  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  codec_allocator_->most_recent_config->codec_type = CodecType::kSoftware;
  codec_allocator_->most_recent_config->on_buffers_available_cb.Run();
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kSoftwareCodec,
                                      1);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameEligibility_NotRecordedWithoutBlockModel) {
  base::HistogramTester histogram_tester;
  // kMediaCodecBlockModelOutput alone does nothing without block model and
  // must not activate its field trial.
  block_model_feature_list_.InitWithFeaturesAndParameters(
      {{kMediaCodecBlockModelOutput, {}}}, {kMediaCodecBlockModel});
  auto* output_trial =
      base::FeatureList::GetFieldTrial(kMediaCodecBlockModelOutput);
  ASSERT_TRUE(output_trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(output_trial->trial_name()));

  ON_CALL(*device_info_, SdkVersionFull())
      .WillByDefault(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));
  is_surface_control_enabled_ = true;
  UseMockMediaLog();
  EXPECT_CALL(*media_log_,
              DoAddLogRecordLogString(HasSubstr("MediaCodec OutputFrame:")))
      .Times(0);

  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));

  histogram_tester.ExpectTotalCount(kOutputFrameEligibilityHistogram, 0);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(output_trial->trial_name()));
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameEligibility_NoBlockModelWithMediaCrypto) {
  base::HistogramTester histogram_tester;
  // Without kMediaCodecBlockModelEncrypted, a MediaCrypto disables block model.
  block_model_feature_list_.InitWithFeatures(
      {kMediaCodecBlockModel, kMediaCodecBlockModelOutput},
      {kMediaCodecBlockModelEncrypted});
  ON_CALL(*device_info_, SdkVersionFull())
      .WillByDefault(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));
  is_surface_control_enabled_ = true;
  CreateCdm(/*has_media_crypto_context=*/true,
            /*require_secure_video_decoder=*/false);
  UseMockMediaLog();
  ExpectOutputFrameLog("off: no_block_model");

  ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(
      TestVideoConfig::Large(codec_)));
  ASSERT_TRUE(codec_allocator_->most_recent_config->media_crypto);
  codec_allocator_->most_recent_config->on_buffers_available_cb.Run();
  ASSERT_TRUE(codec_allocator_->ProvideMockCodecAsync());

  histogram_tester.ExpectUniqueSample(kOutputFrameEligibilityHistogram,
                                      OutputFrameEligibility::kNoBlockModel, 1);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameEligibility_DoesNotActivateTrialWhenIneligible) {
  block_model_feature_list_.InitWithFeaturesAndParameters(
      {{kMediaCodecBlockModel, {}}, {kMediaCodecBlockModelOutput, {}}}, {});
  auto* output_trial =
      base::FeatureList::GetFieldTrial(kMediaCodecBlockModelOutput);
  ASSERT_TRUE(output_trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(output_trial->trial_name()));

  ON_CALL(*device_info_, SdkVersionFull())
      .WillByDefault(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));
  // SurfaceControl is off, so the feature must not be queried.
  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(output_trial->trial_name()));
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameEligibility_ActivatesTrialWhenEligible) {
  block_model_feature_list_.InitWithFeaturesAndParameters(
      {{kMediaCodecBlockModel, {}}, {kMediaCodecBlockModelOutput, {}}}, {});
  auto* output_trial =
      base::FeatureList::GetFieldTrial(kMediaCodecBlockModelOutput);
  ASSERT_TRUE(output_trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(output_trial->trial_name()));

  ON_CALL(*device_info_, SdkVersionFull())
      .WillByDefault(
          Return(base::android::android_info::SDK_VERSION_FULL_CINNAMON_BUN_2));
  is_surface_control_enabled_ = true;
  ASSERT_TRUE(InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_)));

  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(output_trial->trial_name()));
}

TEST_P(MediaCodecVideoDecoderTest, CodecSelectionFallback) {
  const auto config = TestVideoConfig::NormalEncrypted(codec_);
  struct {
    std::vector<MediaCodecDecoderInfo> infos;
    bool require_secure;
    bool use_overlay;
    std::string expected_name;
  } kCases[] = {
      {{MakeDecoderInfo(config.profile(), false, SecureCodecCapability::kAny,
                        "c2.test.hw.decoder")},
       false,
       false,
       "c2.test.hw.decoder"},
      {{MakeDecoderInfo(config.profile(), true, SecureCodecCapability::kAny,
                        "c2.test.sw.decoder")},
       false,
       false,
       "c2.test.sw.decoder"},
      {{MakeDecoderInfo(config.profile(), false, SecureCodecCapability::kClear,
                        "c2.test.clear.decoder")},
       true,
       true,
       ""},
  };

  for (const auto& tc : kCases) {
    SetDecoderInfoCacheForTesting(tc.infos);
    CreateCdm(true, tc.require_secure);
    if (tc.use_overlay) {
      ASSERT_TRUE(InitializeWithOverlay_OneDecodePending(config));
    } else {
      ASSERT_TRUE(InitializeWithTextureOwner_OneDecodePending(config));
    }
    EXPECT_EQ(codec_allocator_->most_recent_config->name, tc.expected_name);
    mcvd_.reset();
    base::RunLoop().RunUntilIdle();
  }
}

TEST_P(MediaCodecVideoDecoderTest, ElidesEOSForConfigChangeWithCachedDecoder) {
  const auto large_config = TestVideoConfig::Large(codec_);
  const auto normal_config = TestVideoConfig::Normal(codec_);
  const std::string codec_name = "c2.google.mock.codec." + GetCodecName(codec_);
  SetDecoderInfoCacheForTesting(std::vector<MediaCodecDecoderInfo>{
      MakeDecoderInfo(large_config.profile(), false,
                      SecureCodecCapability::kClear, codec_name)});

  auto* codec = InitializeFully_OneDecodePending(large_config);
  ASSERT_TRUE(codec);
  EXPECT_EQ(codec_allocator_->most_recent_config->name, codec_name);

  codec->AcceptOneInput();
  codec->ProduceOneOutput();
  PumpCodec();

  EXPECT_CALL(*codec, Flush()).Times(0);
  EXPECT_CALL(decode_cb_,
              Run(HasStatusCode(
                  DecoderStatus::Codes::kElidedEndOfStreamForConfigChange)));
  mcvd_->Decode(DecoderBuffer::CreateEOSBuffer(normal_config),
                decode_cb_.Get());
  PumpCodec();
  testing::Mock::VerifyAndClearExpectations(&decode_cb_);
  if (codec_ == VideoCodec::kVP8) {
    DoReset();
  }
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameProbe_ProbesAndRendersViaSurface) {
  if (!output_frame_test_utils::CreateTestAhb(
           TestVideoConfig::LargeCodedSize(),
           output_frame_test_utils::kDefaultTestAhbUsage |
               AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY)
           .is_valid()) {
    GTEST_SKIP() << "Can't allocate an overlay AHardwareBuffer on this device.";
  }
  is_surface_control_enabled_ = true;
  EnableBlockModel(/*enable_output=*/true);
  UseMockMediaLog();
  ExpectOutputFrameLog("eligible/GaneshGL");
  EXPECT_CALL(*media_log_,
              DoAddLogRecordLogString(testing::AllOf(
                  HasSubstr("OutputFrame format:"), HasSubstr("status=0"))))
      .Times(1);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  EXPECT_CALL(*codec, GetOutputFrame(_))
      .Times(3)
      .WillRepeatedly([](int) -> OutputFrameResult {
        return output_frame_test_utils::CreateTestAhb(
            TestVideoConfig::LargeCodedSize(),
            output_frame_test_utils::kDefaultTestAhbUsage |
                AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY);
      });
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillOnce(DequeueNonEmptyBuffer(1))
      .WillOnce(DequeueNonEmptyBuffer(2))
      .WillOnce(DequeueNonEmptyBuffer(3))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));
  EXPECT_CALL(*codec, ReleaseOutputBuffer(_, false)).Times(AnyNumber());
  EXPECT_CALL(*codec, ReleaseOutputBuffer(0, true));
  EXPECT_CALL(*video_frame_factory_, MockCreateVideoFrame(_, _, _, _, _, _, _))
      .Times(4)
      .WillOnce(testing::WithArg<0>([](CodecOutputBuffer* output_buffer) {
        EXPECT_TRUE(output_buffer->ReleaseToSurface());
      }))
      .WillRepeatedly(Return());

  codec->AcceptOneInput();
  PumpCodec();

  EXPECT_TRUE(most_recent_frame_);
  histogram_tester.ExpectUniqueSample(OutputFrameStatusHistogram(codec_),
                                      OutputFrameStatus::kOk, 3);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.OverlayCapable", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.AhbFormat",
      AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, 1);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameProbe_FormatChangeProbesAgain) {
  base::android::ScopedHardwareBufferHandle probe_ahb =
      output_frame_test_utils::CreateTestAhb(TestVideoConfig::LargeCodedSize());
  if (!probe_ahb.is_valid() ||
      (probe_ahb.Describe().usage & AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY)) {
    GTEST_SKIP()
        << "Can't allocate a non-overlay AHardwareBuffer on this device.";
  }
  is_surface_control_enabled_ = true;
  EnableBlockModel(/*enable_output=*/true);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  EXPECT_CALL(*codec, GetOutputFrame(_))
      .Times(6)
      .WillRepeatedly([](int) -> OutputFrameResult {
        return output_frame_test_utils::CreateTestAhb(
            TestVideoConfig::LargeCodedSize());
      });
  EXPECT_CALL(*codec, GetOutputSizeAndCropRect(_, _))
      .WillOnce(
          DoAll(testing::SetArgReferee<0>(TestVideoConfig::LargeCodedSize()),
                testing::SetArgReferee<1>(
                    gfx::Rect(TestVideoConfig::LargeCodedSize())),
                Return(MediaCodecResult::Codes::kOk)));
  // 4 buffers in the first format (3 probed, 1 past budget), format change,
  // then 4 buffers in the second format (3 probed, 1 past budget).
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillOnce(DequeueNonEmptyBuffer(1))
      .WillOnce(DequeueNonEmptyBuffer(2))
      .WillOnce(DequeueNonEmptyBuffer(3))
      .WillOnce(Return(MediaCodecResult::Codes::kOutputFormatChanged))
      .WillOnce(DequeueNonEmptyBuffer(4))
      .WillOnce(DequeueNonEmptyBuffer(5))
      .WillOnce(DequeueNonEmptyBuffer(6))
      .WillOnce(DequeueNonEmptyBuffer(7))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));

  codec->AcceptOneInput();
  PumpCodec();

  histogram_tester.ExpectUniqueSample(OutputFrameStatusHistogram(codec_),
                                      OutputFrameStatus::kOk, 6);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.OverlayCapable", false, 2);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.AhbFormat",
      AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, 2);
}

TEST_P(MediaCodecVideoDecoderTest, OutputFrameProbe_RejectedBufferIsRecorded) {
  constexpr uint64_t kCpuUsage = AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN |
                                 AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN;
  base::android::ScopedHardwareBufferHandle cpu_ahb =
      output_frame_test_utils::CreateTestAhb(TestVideoConfig::LargeCodedSize(),
                                             kCpuUsage);
  if (!cpu_ahb.is_valid() ||
      (cpu_ahb.Describe().usage & AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE)) {
    GTEST_SKIP()
        << "Can't allocate a non-GPU-sampled AHardwareBuffer on this device.";
  }
  const bool expected_overlay_capable =
      (cpu_ahb.Describe().usage & AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY) != 0;

  is_surface_control_enabled_ = true;
  EnableBlockModel(/*enable_output=*/true);
  UseMockMediaLog();
  ExpectOutputFrameLog("eligible/GaneshGL");
  EXPECT_CALL(*media_log_,
              DoAddLogRecordLogString(testing::AllOf(
                  HasSubstr("OutputFrame format:"), HasSubstr("status=8"))))
      .Times(1);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  EXPECT_CALL(*codec, GetOutputFrame(_))
      .WillOnce(
          [&cpu_ahb](int) -> OutputFrameResult { return std::move(cpu_ahb); });
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));

  codec->AcceptOneInput();
  PumpCodec();

  EXPECT_TRUE(most_recent_frame_);
  histogram_tester.ExpectUniqueSample(OutputFrameStatusHistogram(codec_),
                                      OutputFrameStatus::kNotGpuSampleable, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.OverlayCapable",
      expected_overlay_capable, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.AhbFormat",
      AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, 1);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameProbe_RecordsDiscardedBufferDuringDeferredFlush) {
  base::android::ScopedHardwareBufferHandle ahb =
      output_frame_test_utils::CreateTestAhb(TestVideoConfig::LargeCodedSize());
  if (!ahb.is_valid()) {
    GTEST_SKIP() << "Can't allocate an AHardwareBuffer on this device.";
  }
  const bool expected_overlay_capable =
      (ahb.Describe().usage & AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY) != 0;

  is_surface_control_enabled_ = true;
  EnableBlockModel(/*enable_output=*/true);
  UseMockMediaLog();
  ExpectOutputFrameLog("eligible/GaneshGL");
  EXPECT_CALL(*media_log_,
              DoAddLogRecordLogString(testing::AllOf(
                  HasSubstr("OutputFrame format:"), HasSubstr("status=0"))))
      .Times(1);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  // Move the codec out of kFlushed so Reset() defers the flush.
  codec->AcceptOneInput();
  PumpCodec();
  DoReset();

  EXPECT_CALL(*codec, GetOutputFrame(_))
      .WillOnce([&ahb](int) -> OutputFrameResult { return std::move(ahb); });
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));
  EXPECT_CALL(*video_frame_factory_, MockCreateVideoFrame(_, _, _, _, _, _, _))
      .Times(0);

  PumpCodec();

  EXPECT_FALSE(most_recent_frame_);
  histogram_tester.ExpectUniqueSample(OutputFrameStatusHistogram(codec_),
                                      OutputFrameStatus::kOk, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.OverlayCapable",
      expected_overlay_capable, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Android.MediaCodec.OutputFrame.AhbFormat",
      AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, 1);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameProbe_FailedCallRecordsStatusOnly) {
  is_surface_control_enabled_ = true;
  EnableBlockModel(/*enable_output=*/true);
  UseMockMediaLog();
  ExpectOutputFrameLog("eligible/GaneshGL");
  EXPECT_CALL(*media_log_,
              DoAddLogRecordLogString(HasSubstr("OutputFrame format:")))
      .Times(0);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  EXPECT_CALL(*codec, GetOutputFrame(_)).WillOnce([](int) -> OutputFrameResult {
    return base::unexpected(OutputFrameStatus::kNoHardwareBuffer);
  });
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));

  codec->AcceptOneInput();
  PumpCodec();

  EXPECT_TRUE(most_recent_frame_);
  histogram_tester.ExpectUniqueSample(OutputFrameStatusHistogram(codec_),
                                      OutputFrameStatus::kNoHardwareBuffer, 1);
  histogram_tester.ExpectTotalCount(
      "Media.Android.MediaCodec.OutputFrame.OverlayCapable", 0);
  histogram_tester.ExpectTotalCount(
      "Media.Android.MediaCodec.OutputFrame.AhbFormat", 0);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameProbe_DoesNotProbeWhenIneligible) {
  is_surface_control_enabled_ = false;
  EnableBlockModel(/*enable_output=*/true);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  EXPECT_CALL(*codec, GetOutputFrame(_)).Times(0);
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));

  codec->AcceptOneInput();
  PumpCodec();

  histogram_tester.ExpectTotalCount(OutputFrameStatusHistogram(codec_), 0);
}

TEST_P(MediaCodecVideoDecoderTest,
       OutputFrameProbe_DoesNotProbeWhenFeatureDisabled) {
  is_surface_control_enabled_ = true;
  EnableBlockModel(/*enable_output=*/false);

  base::HistogramTester histogram_tester;
  auto* codec =
      InitializeFully_OneDecodePending(TestVideoConfig::Large(codec_));
  ASSERT_TRUE(codec);

  EXPECT_CALL(*codec, GetOutputFrame(_)).Times(0);
  EXPECT_CALL(*codec, DequeueOutputBuffer(_, _, _, _, _, _, _))
      .WillOnce(DequeueNonEmptyBuffer(0))
      .WillRepeatedly(Return(MediaCodecResult::Codes::kTryAgainLater));

  codec->AcceptOneInput();
  PumpCodec();

  histogram_tester.ExpectTotalCount(OutputFrameStatusHistogram(codec_), 0);
}

static std::vector<VideoCodec> GetTestList() {
  std::vector<VideoCodec> test_codecs;

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
  test_codecs.push_back(VideoCodec::kH264);
#endif

  if (MediaCodecUtil::IsVp8DecoderAvailable())
    test_codecs.push_back(VideoCodec::kVP8);
  test_codecs.push_back(VideoCodec::kVP9);
  if (HasAv1Decoder()) {
    test_codecs.push_back(VideoCodec::kAV1);
  }
  return test_codecs;
}

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
static std::vector<VideoCodec> GetH264() {
  return std::vector<VideoCodec>(1, VideoCodec::kH264);
}
#endif

// TODO(crbug.com/40169704): Uncomment once MediaCodecVideoDecoderVp9Test
// is fixed.
// static std::vector<VideoCodec> GetVp9IfAvailable() {
//   return MediaCodecUtil::IsVp9DecoderAvailable()
//              ? std::vector<VideoCodec>(1, VideoCodec::kVP9)
//              : std::vector<VideoCodec>();
// }

static std::vector<VideoCodec> GetAv1IfAvailable() {
  return HasAv1Decoder() ? std::vector<VideoCodec>(1, VideoCodec::kAV1)
                         : std::vector<VideoCodec>();
}

INSTANTIATE_TEST_SUITE_P(MediaCodecVideoDecoderTest,
                         MediaCodecVideoDecoderTest,
                         testing::ValuesIn(GetTestList()));

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
INSTANTIATE_TEST_SUITE_P(MediaCodecVideoDecoderH264Test,
                         MediaCodecVideoDecoderH264Test,
                         testing::ValuesIn(GetH264()));
#endif

// TODO(crbug.com/40169704): Uncomment once MediaCodecVideoDecoderVp9Test
// is fixed.
// INSTANTIATE_TEST_SUITE_P(MediaCodecVideoDecoderVp9Test,
//                          MediaCodecVideoDecoderVp9Test,
//                          testing::ValuesIn(GetVp9IfAvailable()));

INSTANTIATE_TEST_SUITE_P(MediaCodecVideoDecoderAV1Test,
                         MediaCodecVideoDecoderAV1Test,
                         testing::ValuesIn(GetAv1IfAvailable()));

// TODO(crbug.com/40169704): Remove this annotation once
// MediaCodecVideoDecoderVp9Test is fixed.
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(MediaCodecVideoDecoderVp9Test);
// This test suite is empty on some OSes.
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(MediaCodecVideoDecoderAV1Test);
// For builds without proprietary codecs
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(MediaCodecVideoDecoderH264Test);

}  // namespace media
