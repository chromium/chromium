// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d12_video_encode_accelerator.h"

#include "base/functional/callback_helpers.h"
#include "base/strings/stringprintf.h"
#include "base/test/task_environment.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "media/base/media_util.h"
#include "media/base/video_bitrate_allocation.h"
#include "media/base/win/d3d12_mocks.h"
#include "media/base/win/d3d12_video_mocks.h"
#include "media/gpu/windows/d3d12_video_encode_delegate.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"

using media::SetComPointeeAndReturnOk;
using testing::_;
using testing::Mock;
using testing::NiceMock;
using testing::Return;

namespace media {
namespace {

constexpr VideoCodecProfile kSupportedProfile = H264PROFILE_MAIN;
constexpr gfx::Size kSupportedSize{1920, 1080};

class MockVideoEncodeAcceleratorClient : public VideoEncodeAccelerator::Client {
 public:
  MockVideoEncodeAcceleratorClient() = default;
  ~MockVideoEncodeAcceleratorClient() override = default;

  MOCK_METHOD3(RequireBitstreamBuffers,
               void(unsigned int, const gfx::Size&, size_t));
  MOCK_METHOD2(BitstreamBufferReady,
               void(int32_t, const BitstreamBufferMetadata&));
  MOCK_METHOD1(NotifyErrorStatus, void(const EncoderStatus&));
  MOCK_METHOD1(NotifyEncoderInfoChange, void(const VideoEncoderInfo&));
};

class MockVideoEncoderDelegate : public D3D12VideoEncodeDelegate {
 public:
  MockVideoEncoderDelegate(ID3D12VideoDevice3* video_device,
                           const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
                           VideoCodecProfile profile)
      : D3D12VideoEncodeDelegate(video_device, gpu_workarounds) {}

  MOCK_METHOD1(Initialize, EncoderStatus(VideoEncodeAccelerator::Config));
  MOCK_METHOD(size_t, GetMaxNumOfRefFrames, (), (const, override));
  MOCK_METHOD(size_t, GetMaxNumOfManualRefBuffers, (), (const, override));
  MOCK_METHOD(bool, SupportsRateControlReconfiguration, (), (const, override));
  MOCK_METHOD(bool,
              UpdateRateControl,
              (const VideoBitrateAllocation&, uint32_t),
              (override));
  MOCK_METHOD((base::expected<EncodeResult, EncoderStatus>),
              Encode,
              (D3D12PictureBuffer,
               const gfx::Rect&,
               const gfx::ColorSpace&,
               const BitstreamBuffer&,
               const VideoEncoder::EncodeOptions&,
               const gfx::HDRMetadata&,
               base::TimeDelta),
              (override));
  MOCK_METHOD(EncoderStatus,
              EncodeImpl,
              (ID3D12Resource*,
               UINT,
               const VideoEncoder::EncodeOptions&,
               const gfx::ColorSpace&,
               const gfx::HDRMetadata&),
              (override));

 protected:
  MOCK_METHOD(EncoderStatus,
              InitializeVideoEncoder,
              (const VideoEncodeAccelerator::Config&));
};

class MockVideoEncoderDelegateFactory
    : public D3D12VideoEncodeAccelerator::VideoEncodeDelegateFactoryInterface {
 public:
  ~MockVideoEncoderDelegateFactory() override = default;

  std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
      ID3D12VideoDevice3* video_device,
      VideoCodecProfile profile) override {
    gpu::GpuDriverBugWorkarounds gpu_workarounds{};
    auto encoder_delegate =
        std::make_unique<NiceMock<MockVideoEncoderDelegate>>(
            video_device, gpu_workarounds, profile);
    ON_CALL(*encoder_delegate, Initialize(_))
        .WillByDefault(Return(EncoderStatus::Codes::kOk));
    ON_CALL(*encoder_delegate, GetMaxNumOfRefFrames())
        .WillByDefault(Return(16));
    ON_CALL(*encoder_delegate, GetMaxNumOfManualRefBuffers())
        .WillByDefault(Return(0));
    ON_CALL(*encoder_delegate, Encode(_, _, _, _, _, _, _))
        .WillByDefault(
            [](D3D12PictureBuffer, const gfx::Rect&, const gfx::ColorSpace&,
               const BitstreamBuffer& bitstream_buffer,
               const VideoEncoder::EncodeOptions&, const gfx::HDRMetadata&,
               base::TimeDelta)
                -> base::expected<D3D12VideoEncodeDelegate::EncodeResult,
                                  EncoderStatus> {
              return D3D12VideoEncodeDelegate::EncodeResult{
                  bitstream_buffer.id()};
            });
    return std::move(encoder_delegate);
  }

  VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles(
      ID3D12VideoDevice3* video_device,
      const std::vector<D3D12_VIDEO_ENCODER_CODEC>& codecs) override {
    EXPECT_TRUE(video_device);
    VideoEncodeAccelerator::SupportedProfile profile(kSupportedProfile,
                                                     kSupportedSize, 30, 1);
    profile.scalability_modes.push_back(SVCScalabilityMode::kL1T1);
    profile.gpu_supported_pixel_formats.push_back(PIXEL_FORMAT_NV12);
    profile.gpu_supported_pixel_formats.push_back(PIXEL_FORMAT_BGRA);
    profile.supports_gpu_shared_images = true;
    return {profile};
  }
};

}  // namespace

class D3D12VideoEncodeAcceleratorTest : public testing::Test {
 public:
  ~D3D12VideoEncodeAcceleratorTest() override = default;

 protected:
  void SetUp() override {
    mock_device_ = MakeComPtr<NiceMock<D3D12DeviceMock>>();
    mock_video_device3_ = MakeComPtr<NiceMock<D3D12VideoDevice3Mock>>();
    mock_command_list_ = MakeComPtr<NiceMock<D3D12GraphicsCommandListMock>>();
    mock_resource_ = MakeComPtr<NiceMock<D3D12ResourceMock>>();
    mock_fence_ = MakeComPtr<NiceMock<D3D12FenceMock>>();
    COM_ON_CALL(mock_device_, QueryInterface(IID_ID3D12VideoDevice3, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(mock_video_device3_.Get()));
    COM_ON_CALL(mock_device_, CreateCommandList(_, _, _, _, _, _))
        .WillByDefault(SetComPointeeAndReturnOk<5>(mock_command_list_.Get()));
    COM_ON_CALL(mock_device_, OpenSharedHandle(_, IID_ID3D12Resource, _))
        .WillByDefault(SetComPointeeAndReturnOk<2>(mock_resource_.Get()));
    COM_ON_CALL(mock_device_, CreateFence(_, _, IID_ID3D12Fence, _))
        .WillByDefault(SetComPointeeAndReturnOk<3>(mock_fence_.Get()));

    video_encode_accelerator_.reset(
        new D3D12VideoEncodeAccelerator(mock_device_, {}));
    client_ = std::make_unique<NiceMock<MockVideoEncodeAcceleratorClient>>();
    static_cast<D3D12VideoEncodeAccelerator*>(video_encode_accelerator_.get())
        ->SetEncoderFactoryForTesting(
            std::make_unique<MockVideoEncoderDelegateFactory>());
    test_sii_ = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  }

  VideoEncodeAccelerator::Config SupportedProfileToConfig(
      const VideoEncodeAccelerator::SupportedProfile& profile) {
    return VideoEncodeAccelerator::Config(
        profile.gpu_supported_pixel_formats.front(), profile.max_resolution,
        profile.profile, Bitrate::ConstantBitrate(300000u),
        profile.max_framerate_numerator,
        VideoEncodeAccelerator::Config::StorageType::kShmem,
        VideoEncodeAccelerator::Config::ContentType::kCamera);
  }

  scoped_refptr<VideoFrame> CreateTestVideoFrame(
      const gfx::Size& coded_size = kSupportedSize,
      const std::optional<gfx::Rect>& visible_rect = std::nullopt) {
    gfx::GpuMemoryBufferHandle fake_handle(
        gfx::DXGIHandle::CreateFakeForTest());

    const auto si_usage = gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                          gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
    auto shared_image = test_sii_->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, coded_size, gfx::ColorSpace(),
         gpu::SharedImageUsageSet(si_usage), "D3D12VideoEncodeAcceleratorTest"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ,
        std::move(fake_handle));
    return media::VideoFrame::WrapMappableSharedImage(
        std::move(shared_image), test_sii_->GenVerifiedSyncToken(),
        base::NullCallback(), visible_rect.value_or(gfx::Rect(coded_size)),
        kSupportedSize, base::TimeDelta{});
  }

  void WaitForEncoderTasksToComplete() const {
    base::RunLoop run_loop;
    auto* d3d12_video_encode_accelerator =
        static_cast<D3D12VideoEncodeAccelerator*>(
            video_encode_accelerator_.get());
    d3d12_video_encode_accelerator->GetEncoderTaskRunnerForTesting()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void CheckInputFramesQueueAndBitstreamBuffersAreEitherEmpty() const {
    auto* d3d12_video_encode_accelerator =
        static_cast<D3D12VideoEncodeAccelerator*>(
            video_encode_accelerator_.get());
    base::RunLoop run_loop;
    d3d12_video_encode_accelerator->GetEncoderTaskRunnerForTesting()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](const D3D12VideoEncodeAccelerator* encoder,
               base::OnceClosure quit_closure) {
              EXPECT_TRUE(encoder->GetInputFramesQueueSizeForTesting() == 0 ||
                          encoder->GetBitstreamBuffersSizeForTesting() == 0);
              std::move(quit_closure).Run();
            },
            d3d12_video_encode_accelerator, run_loop.QuitClosure()));
    run_loop.Run();
  }

  size_t GetSharedHandleCacheSizeForTesting() const {
    auto* d3d12_video_encode_accelerator =
        static_cast<D3D12VideoEncodeAccelerator*>(
            video_encode_accelerator_.get());
    size_t cache_size = 0;
    base::RunLoop run_loop;
    d3d12_video_encode_accelerator->GetEncoderTaskRunnerForTesting()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](const D3D12VideoEncodeAccelerator* encoder,
                          size_t* cache_size, base::OnceClosure quit_closure) {
                         *cache_size =
                             encoder->GetSharedHandleCacheSizeForTesting();
                         std::move(quit_closure).Run();
                       },
                       d3d12_video_encode_accelerator, &cache_size,
                       run_loop.QuitClosure()));
    run_loop.Run();
    return cache_size;
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<MediaLog> media_log_ = std::make_unique<NullMediaLog>();
  Microsoft::WRL::ComPtr<D3D12DeviceMock> mock_device_;
  Microsoft::WRL::ComPtr<D3D12VideoDevice3Mock> mock_video_device3_;
  Microsoft::WRL::ComPtr<D3D12GraphicsCommandListMock> mock_command_list_;
  Microsoft::WRL::ComPtr<D3D12ResourceMock> mock_resource_;
  Microsoft::WRL::ComPtr<D3D12FenceMock> mock_fence_;
  std::unique_ptr<VideoEncodeAccelerator> video_encode_accelerator_;
  std::unique_ptr<MockVideoEncodeAcceleratorClient> client_;
  scoped_refptr<gpu::TestSharedImageInterface> test_sii_;
};

TEST_F(D3D12VideoEncodeAcceleratorTest, SupportedProfilesCanBeInitialized) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  for (const auto& profile :
       d3d12_video_encode_accelerator->GetSupportedProfiles()) {
    auto config = SupportedProfileToConfig(profile);
    for (SVCScalabilityMode svc_mode : profile.scalability_modes) {
      SCOPED_TRACE(base::StringPrintf("Testing profile %s, scalability mode %s",
                                      GetProfileName(profile.profile).c_str(),
                                      GetScalabilityModeName(svc_mode)));
      ASSERT_GE(svc_mode, SVCScalabilityMode::kL1T1);
      ASSERT_LE(svc_mode, SVCScalabilityMode::kL1T3);
      config.spatial_layers = {{
          .width = config.input_visible_size.width(),
          .height = config.input_visible_size.height(),
          .bitrate_bps = config.bitrate.target_bps(),
          .framerate = config.framerate,
          .num_of_temporal_layers = static_cast<uint8_t>(
              static_cast<int>(svc_mode) -
              static_cast<int>(SVCScalabilityMode::kL1T1) + 1u),
      }};
      EXPECT_TRUE(d3d12_video_encode_accelerator
                      ->Initialize(config, client_.get(), media_log_->Clone())
                      .is_ok());
      EXPECT_CALL(*client_, NotifyEncoderInfoChange(_))
          .WillOnce([&profile](const VideoEncoderInfo& info) {
            // Verify that GPU-related info from the profile is properly copied
            EXPECT_EQ(info.supports_gpu_shared_images,
                      profile.supports_gpu_shared_images);
            EXPECT_EQ(info.gpu_supported_pixel_formats,
                      profile.gpu_supported_pixel_formats);
          });
      EXPECT_CALL(*client_, NotifyErrorStatus(_)).Times(0);
      WaitForEncoderTasksToComplete();
      Mock::VerifyAndClearExpectations(&client_);
    }
  }
}

TEST_F(D3D12VideoEncodeAcceleratorTest, RejectsUnsupportedConfig) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  EXPECT_FALSE(supported_profiles.empty());
  auto profile = supported_profiles.front();
  auto supported_config = SupportedProfileToConfig(profile);

  constexpr std::pair<VideoCodecProfile, gfx::Size> kUnsupportedConfigs[]{
      {VIDEO_CODEC_PROFILE_UNKNOWN, kSupportedSize},
      {kSupportedProfile,
       gfx::Size(kSupportedSize.width(), kSupportedSize.height() + 1)},
      {kSupportedProfile,
       gfx::Size(kSupportedSize.width() + 1, kSupportedSize.height())},
  };
  for (const auto& [video_codec_profile, size] : kUnsupportedConfigs) {
    auto bad_config = supported_config;
    bad_config.output_profile = video_codec_profile;
    bad_config.input_visible_size = size;
    EXPECT_FALSE(
        d3d12_video_encode_accelerator
            ->Initialize(bad_config, client_.get(), media_log_->Clone())
            .is_ok());
    // Errors should be returned early and InitializeTask() should not be
    // called.
    EXPECT_CALL(*client_, NotifyEncoderInfoChange(_)).Times(0);
    EXPECT_CALL(*client_, NotifyErrorStatus(_)).Times(0);
    WaitForEncoderTasksToComplete();
    Mock::VerifyAndClearExpectations(&client_);
  }

  // Unsupported number of temporal layers.
  auto bad_config = supported_config;
  bad_config.spatial_layers = {{
      .width = supported_config.input_visible_size.width(),
      .height = supported_config.input_visible_size.height(),
      .bitrate_bps = supported_config.bitrate.target_bps(),
      .framerate = supported_config.framerate,
      .num_of_temporal_layers = 4,  // Unsupported number of temporal layers.
  }};

  EXPECT_FALSE(d3d12_video_encode_accelerator
                   ->Initialize(bad_config, client_.get(), media_log_->Clone())
                   .is_ok());
  EXPECT_CALL(*client_, NotifyEncoderInfoChange(_)).Times(0);
  EXPECT_CALL(*client_, NotifyErrorStatus(_)).Times(0);
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(&client_);
}

TEST_F(D3D12VideoEncodeAcceleratorTest,
       InputFramesQueueAndBitstreamBuffersAreEitherEmptyForMappableSIEncoding) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  EXPECT_FALSE(supported_profiles.empty());
  auto profile = supported_profiles.front();
  auto supported_config = SupportedProfileToConfig(profile);

  unsigned bitstream_buffer_count = 0;
  size_t bitstream_buffer_size = 0;
  EXPECT_CALL(*client_, RequireBitstreamBuffers(_, _, _))
      .WillOnce(
          [&](unsigned int count, const gfx::Size& size, size_t size_in_bytes) {
            bitstream_buffer_count = count;
            bitstream_buffer_size = size_in_bytes;
          });
  EXPECT_TRUE(
      d3d12_video_encode_accelerator
          ->Initialize(supported_config, client_.get(), media_log_->Clone())
          .is_ok());
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(&client_);

  std::vector<std::pair<int, base::UnsafeSharedMemoryRegion>> bitstream_buffers;
  for (unsigned i = 0; i < bitstream_buffer_count; ++i) {
    BitstreamBuffer bitstream_buffer(
        i, base::UnsafeSharedMemoryRegion::Create(bitstream_buffer_size),
        bitstream_buffer_size);
    bitstream_buffers.emplace_back(i, bitstream_buffer.DuplicateRegion());
    d3d12_video_encode_accelerator->UseOutputBitstreamBuffer(
        std::move(bitstream_buffer));
  }
  WaitForEncoderTasksToComplete();
  CheckInputFramesQueueAndBitstreamBuffersAreEitherEmpty();

  unsigned frame_count = bitstream_buffer_count * 2;
  for (unsigned i = 0; i < frame_count; ++i) {
    d3d12_video_encode_accelerator->Encode(CreateTestVideoFrame(), false);
    WaitForEncoderTasksToComplete();
    CheckInputFramesQueueAndBitstreamBuffersAreEitherEmpty();
  }
}

TEST_F(D3D12VideoEncodeAcceleratorTest, FlushEncoder) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  EXPECT_FALSE(supported_profiles.empty());
  auto profile = supported_profiles.front();
  auto supported_config = SupportedProfileToConfig(profile);

  unsigned bitstream_buffer_count = 0;
  size_t bitstream_buffer_size = 0;
  EXPECT_CALL(*client_, RequireBitstreamBuffers(_, _, _))
      .WillOnce(
          [&](unsigned int count, const gfx::Size& size, size_t size_in_bytes) {
            bitstream_buffer_count = count;
            bitstream_buffer_size = size_in_bytes;
          });
  EXPECT_TRUE(
      d3d12_video_encode_accelerator
          ->Initialize(supported_config, client_.get(), media_log_->Clone())
          .is_ok());
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(&client_);

  // Add a few bitstream buffers
  for (unsigned i = 0; i < 4; ++i) {
    BitstreamBuffer bitstream_buffer(
        i, base::UnsafeSharedMemoryRegion::Create(bitstream_buffer_size),
        bitstream_buffer_size);
    d3d12_video_encode_accelerator->UseOutputBitstreamBuffer(
        std::move(bitstream_buffer));
  }

  // Add a few frames to encode
  for (unsigned i = 0; i < 3; ++i) {
    d3d12_video_encode_accelerator->Encode(CreateTestVideoFrame(), false);
  }

  EXPECT_TRUE(d3d12_video_encode_accelerator->IsFlushSupported());

  bool flush_done = false;
  d3d12_video_encode_accelerator->Flush(base::BindOnce(
      [](bool* flush_done, bool success) {
        *flush_done = true;
        EXPECT_TRUE(success);
      },
      &flush_done));

  WaitForEncoderTasksToComplete();
  EXPECT_TRUE(flush_done);
}

TEST_F(D3D12VideoEncodeAcceleratorTest, SharedHandleCaching) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  EXPECT_FALSE(supported_profiles.empty());
  auto profile = supported_profiles.front();
  auto supported_config = SupportedProfileToConfig(profile);

  unsigned bitstream_buffer_count = 0;
  size_t bitstream_buffer_size = 0;
  EXPECT_CALL(*client_, RequireBitstreamBuffers(_, _, _))
      .WillOnce(
          [&](unsigned int count, const gfx::Size& size, size_t size_in_bytes) {
            bitstream_buffer_count = count;
            bitstream_buffer_size = size_in_bytes;
          });
  EXPECT_TRUE(
      d3d12_video_encode_accelerator
          ->Initialize(supported_config, client_.get(), media_log_->Clone())
          .is_ok());
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(&client_);
  for (unsigned i = 0; i < 4; ++i) {
    BitstreamBuffer bitstream_buffer(
        i, base::UnsafeSharedMemoryRegion::Create(bitstream_buffer_size),
        bitstream_buffer_size);
    d3d12_video_encode_accelerator->UseOutputBitstreamBuffer(
        std::move(bitstream_buffer));
  }
  EXPECT_EQ(GetSharedHandleCacheSizeForTesting(), 0u);
  for (unsigned i = 0; i < 3; ++i) {
    d3d12_video_encode_accelerator->Encode(CreateTestVideoFrame(), false);
  }
  WaitForEncoderTasksToComplete();
  EXPECT_EQ(GetSharedHandleCacheSizeForTesting(), 3u);
}

TEST_F(D3D12VideoEncodeAcceleratorTest,
       InitializationFailForManualReferenceIfNotSupported) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  EXPECT_FALSE(supported_profiles.empty());
  auto profile = supported_profiles.front();
  auto config = SupportedProfileToConfig(profile);
  config.manual_reference_buffer_control = true;

  // Initialization should return success, but later notified of failure.
  EXPECT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config, client_.get(), media_log_->Clone())
                  .is_ok());
  EXPECT_CALL(*client_, NotifyEncoderInfoChange).Times(0);
  EXPECT_CALL(*client_, NotifyErrorStatus(_));
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(&client_);
}

// Verifies that when DoEncodeTask fails, TryEncodeFrames breaks out of the
// loop and does not process subsequent frames.
TEST_F(D3D12VideoEncodeAcceleratorTest, EncodeErrorStopsProcessingNextFrames) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());

  // Set up a factory that makes Encode fail on the first call.
  class FailFirstEncodeFactory : public D3D12VideoEncodeAccelerator::
                                     VideoEncodeDelegateFactoryInterface {
   public:
    int encode_call_count_ = 0;

    std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
        ID3D12VideoDevice3* video_device,
        VideoCodecProfile profile) override {
      gpu::GpuDriverBugWorkarounds gpu_workarounds{};
      auto encoder_delegate =
          std::make_unique<NiceMock<MockVideoEncoderDelegate>>(
              video_device, gpu_workarounds, profile);
      ON_CALL(*encoder_delegate, Initialize(_))
          .WillByDefault(Return(EncoderStatus::Codes::kOk));
      ON_CALL(*encoder_delegate, GetMaxNumOfRefFrames())
          .WillByDefault(Return(16));
      ON_CALL(*encoder_delegate, GetMaxNumOfManualRefBuffers())
          .WillByDefault(Return(0));
      ON_CALL(*encoder_delegate, Encode(_, _, _, _, _, _, _))
          .WillByDefault(
              [this](D3D12PictureBuffer, const gfx::Rect&,
                     const gfx::ColorSpace&,
                     const BitstreamBuffer& bitstream_buffer,
                     const VideoEncoder::EncodeOptions&,
                     const gfx::HDRMetadata&, base::TimeDelta)
                  -> base::expected<D3D12VideoEncodeDelegate::EncodeResult,
                                    EncoderStatus> {
                ++encode_call_count_;
                if (encode_call_count_ == 1) {
                  return base::unexpected(
                      EncoderStatus(EncoderStatus::Codes::kBadReferenceBuffer,
                                    "Simulated encode failure"));
                }
                return D3D12VideoEncodeDelegate::EncodeResult{
                    bitstream_buffer.id()};
              });
      return std::move(encoder_delegate);
    }

    VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles(
        ID3D12VideoDevice3* video_device,
        const std::vector<D3D12_VIDEO_ENCODER_CODEC>& codecs) override {
      VideoEncodeAccelerator::SupportedProfile profile(kSupportedProfile,
                                                       kSupportedSize, 30, 1);
      profile.scalability_modes.push_back(SVCScalabilityMode::kL1T1);
      profile.gpu_supported_pixel_formats.push_back(PIXEL_FORMAT_NV12);
      profile.gpu_supported_pixel_formats.push_back(PIXEL_FORMAT_BGRA);
      profile.supports_gpu_shared_images = true;
      return {profile};
    }
  };

  auto fail_factory = std::make_unique<FailFirstEncodeFactory>();
  auto* fail_factory_ptr = fail_factory.get();
  d3d12_video_encode_accelerator->SetEncoderFactoryForTesting(
      std::move(fail_factory));

  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  ASSERT_FALSE(supported_profiles.empty());
  auto profile = supported_profiles.front();
  auto config = SupportedProfileToConfig(profile);

  unsigned bitstream_buffer_count = 0;
  size_t bitstream_buffer_size = 0;
  EXPECT_CALL(*client_, RequireBitstreamBuffers(_, _, _))
      .WillOnce(
          [&](unsigned int count, const gfx::Size& size, size_t size_in_bytes) {
            bitstream_buffer_count = count;
            bitstream_buffer_size = size_in_bytes;
          });
  EXPECT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config, client_.get(), media_log_->Clone())
                  .is_ok());
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(client_.get());

  // Queue two frames and two bitstream buffers so TryEncodeFrames has two
  // items to process in its loop.
  for (unsigned i = 0; i < 2; ++i) {
    BitstreamBuffer bitstream_buffer(
        i, base::UnsafeSharedMemoryRegion::Create(bitstream_buffer_size),
        bitstream_buffer_size);
    d3d12_video_encode_accelerator->UseOutputBitstreamBuffer(
        std::move(bitstream_buffer));
  }
  for (unsigned i = 0; i < 2; ++i) {
    d3d12_video_encode_accelerator->Encode(CreateTestVideoFrame(), false);
  }

  EXPECT_CALL(*client_, NotifyErrorStatus(_)).Times(1);
  WaitForEncoderTasksToComplete();
  // Encode should have been called only once: the first call fails, and the
  // loop should break without attempting to encode the second frame.
  EXPECT_EQ(fail_factory_ptr->encode_call_count_, 1);
  Mock::VerifyAndClearExpectations(client_.get());
}

// The delegate crops the input texture down to the visible rectangle it is
// given, so the accelerator has to tell it which region of the texture the
// producer actually filled. A GPU texture is handed over untouched, so its
// visible rectangle is the frame's.
TEST_F(D3D12VideoEncodeAcceleratorTest, ForwardsVisibleRectToDelegate) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());

  // Records the visible rectangle passed to every Encode() call.
  class RecordVisibleRectFactory : public MockVideoEncoderDelegateFactory {
   public:
    std::vector<gfx::Rect> visible_rects_;

    std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
        ID3D12VideoDevice3* video_device,
        VideoCodecProfile profile) override {
      auto encoder_delegate =
          MockVideoEncoderDelegateFactory::CreateVideoEncodeDelegate(
              video_device, profile);
      ON_CALL(*static_cast<MockVideoEncoderDelegate*>(encoder_delegate.get()),
              Encode(_, _, _, _, _, _, _))
          .WillByDefault(
              [this](D3D12PictureBuffer, const gfx::Rect& input_visible_rect,
                     const gfx::ColorSpace&,
                     const BitstreamBuffer& bitstream_buffer,
                     const VideoEncoder::EncodeOptions&,
                     const gfx::HDRMetadata&, base::TimeDelta)
                  -> base::expected<D3D12VideoEncodeDelegate::EncodeResult,
                                    EncoderStatus> {
                visible_rects_.push_back(input_visible_rect);
                return D3D12VideoEncodeDelegate::EncodeResult{
                    bitstream_buffer.id()};
              });
      return encoder_delegate;
    }
  };

  auto factory = std::make_unique<RecordVisibleRectFactory>();
  auto* factory_ptr = factory.get();
  d3d12_video_encode_accelerator->SetEncoderFactoryForTesting(
      std::move(factory));

  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  ASSERT_FALSE(supported_profiles.empty());
  auto config = SupportedProfileToConfig(supported_profiles.front());

  size_t bitstream_buffer_size = 0;
  EXPECT_CALL(*client_, RequireBitstreamBuffers(_, _, _))
      .WillOnce([&](unsigned int, const gfx::Size&, size_t size_in_bytes) {
        bitstream_buffer_size = size_in_bytes;
      });
  ASSERT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config, client_.get(), media_log_->Clone())
                  .is_ok());
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(client_.get());

  d3d12_video_encode_accelerator->UseOutputBitstreamBuffer(BitstreamBuffer(
      0, base::UnsafeSharedMemoryRegion::Create(bitstream_buffer_size),
      bitstream_buffer_size));

  // A 1080p frame delivered in a macroblock aligned 1920x1088 texture.
  gfx::Size coded_size = kSupportedSize;
  coded_size += {0, 8};
  d3d12_video_encode_accelerator->Encode(
      CreateTestVideoFrame(coded_size, gfx::Rect(kSupportedSize)), false);
  WaitForEncoderTasksToComplete();

  ASSERT_EQ(factory_ptr->visible_rects_.size(), 1u);
  EXPECT_EQ(factory_ptr->visible_rects_[0], gfx::Rect(kSupportedSize));
}

// A scalar bitrate reaches the delegate split across the temporal layers like
// the default allocation, 50%, 20% and 30% for L1T3, with its mode and peak.
TEST_F(D3D12VideoEncodeAcceleratorTest,
       SplitsScalarBitrateAcrossTemporalLayers) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());

  // Supports L1T3 and records the allocation of every UpdateRateControl() call.
  class RecordAllocationFactory : public MockVideoEncoderDelegateFactory {
   public:
    std::vector<VideoBitrateAllocation> allocations_;

    std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
        ID3D12VideoDevice3* video_device,
        VideoCodecProfile profile) override {
      auto encoder_delegate =
          MockVideoEncoderDelegateFactory::CreateVideoEncodeDelegate(
              video_device, profile);
      ON_CALL(*static_cast<MockVideoEncoderDelegate*>(encoder_delegate.get()),
              UpdateRateControl(_, _))
          .WillByDefault(
              [this](const VideoBitrateAllocation& allocation, uint32_t) {
                allocations_.push_back(allocation);
                return true;
              });
      return encoder_delegate;
    }

    VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles(
        ID3D12VideoDevice3* video_device,
        const std::vector<D3D12_VIDEO_ENCODER_CODEC>& codecs) override {
      auto profiles = MockVideoEncoderDelegateFactory::GetSupportedProfiles(
          video_device, codecs);
      profiles.front().scalability_modes.push_back(SVCScalabilityMode::kL1T3);
      return profiles;
    }
  };

  auto factory = std::make_unique<RecordAllocationFactory>();
  auto* factory_ptr = factory.get();
  d3d12_video_encode_accelerator->SetEncoderFactoryForTesting(
      std::move(factory));

  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  ASSERT_FALSE(supported_profiles.empty());
  auto config = SupportedProfileToConfig(supported_profiles.front());
  config.spatial_layers = {{
      .width = config.input_visible_size.width(),
      .height = config.input_visible_size.height(),
      .bitrate_bps = config.bitrate.target_bps(),
      .framerate = config.framerate,
      .num_of_temporal_layers = 3,
  }};
  ASSERT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config, client_.get(), media_log_->Clone())
                  .is_ok());
  WaitForEncoderTasksToComplete();

  d3d12_video_encode_accelerator->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(1000000u), 30, std::nullopt);
  d3d12_video_encode_accelerator->RequestEncodingParametersChange(
      Bitrate::VariableBitrate(1000000u, 2000000u), 30, std::nullopt);
  WaitForEncoderTasksToComplete();

  ASSERT_EQ(factory_ptr->allocations_.size(), 2u);
  for (const VideoBitrateAllocation& allocation : factory_ptr->allocations_) {
    EXPECT_EQ(allocation.GetBitrateBps(0, 0), 500000u);
    EXPECT_EQ(allocation.GetBitrateBps(0, 1), 200000u);
    EXPECT_EQ(allocation.GetBitrateBps(0, 2), 300000u);
  }
  EXPECT_EQ(factory_ptr->allocations_[0].GetMode(), Bitrate::Mode::kConstant);
  EXPECT_EQ(factory_ptr->allocations_[1].GetMode(), Bitrate::Mode::kVariable);
  EXPECT_EQ(factory_ptr->allocations_[1].GetPeakBps(), 2000000u);
}

// A scalar bitrate for L1T1 reaches the delegate unchanged: the whole bitrate
// on the single layer.
TEST_F(D3D12VideoEncodeAcceleratorTest, KeepsScalarBitrateForL1T1) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());

  class RecordAllocationFactory : public MockVideoEncoderDelegateFactory {
   public:
    std::vector<VideoBitrateAllocation> allocations_;

    std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
        ID3D12VideoDevice3* video_device,
        VideoCodecProfile profile) override {
      auto encoder_delegate =
          MockVideoEncoderDelegateFactory::CreateVideoEncodeDelegate(
              video_device, profile);
      ON_CALL(*static_cast<MockVideoEncoderDelegate*>(encoder_delegate.get()),
              UpdateRateControl(_, _))
          .WillByDefault(
              [this](const VideoBitrateAllocation& allocation, uint32_t) {
                allocations_.push_back(allocation);
                return true;
              });
      return encoder_delegate;
    }
  };

  auto factory = std::make_unique<RecordAllocationFactory>();
  auto* factory_ptr = factory.get();
  d3d12_video_encode_accelerator->SetEncoderFactoryForTesting(
      std::move(factory));

  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  ASSERT_FALSE(supported_profiles.empty());
  auto config = SupportedProfileToConfig(supported_profiles.front());
  ASSERT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config, client_.get(), media_log_->Clone())
                  .is_ok());
  WaitForEncoderTasksToComplete();

  d3d12_video_encode_accelerator->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(1000000u), 30, std::nullopt);
  WaitForEncoderTasksToComplete();

  ASSERT_EQ(factory_ptr->allocations_.size(), 1u);
  EXPECT_EQ(factory_ptr->allocations_[0].GetBitrateBps(0, 0), 1000000u);
  EXPECT_EQ(factory_ptr->allocations_[0].GetMode(), Bitrate::Mode::kConstant);
}

// A scalar bitrate for L1T2 reaches the delegate split 60% / 40%, like the
// default allocation.
TEST_F(D3D12VideoEncodeAcceleratorTest, SplitsScalarBitrateForL1T2) {
  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());

  class RecordAllocationFactory : public MockVideoEncoderDelegateFactory {
   public:
    std::vector<VideoBitrateAllocation> allocations_;

    std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
        ID3D12VideoDevice3* video_device,
        VideoCodecProfile profile) override {
      auto encoder_delegate =
          MockVideoEncoderDelegateFactory::CreateVideoEncodeDelegate(
              video_device, profile);
      ON_CALL(*static_cast<MockVideoEncoderDelegate*>(encoder_delegate.get()),
              UpdateRateControl(_, _))
          .WillByDefault(
              [this](const VideoBitrateAllocation& allocation, uint32_t) {
                allocations_.push_back(allocation);
                return true;
              });
      return encoder_delegate;
    }

    VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles(
        ID3D12VideoDevice3* video_device,
        const std::vector<D3D12_VIDEO_ENCODER_CODEC>& codecs) override {
      auto profiles = MockVideoEncoderDelegateFactory::GetSupportedProfiles(
          video_device, codecs);
      profiles.front().scalability_modes.push_back(SVCScalabilityMode::kL1T2);
      return profiles;
    }
  };

  auto factory = std::make_unique<RecordAllocationFactory>();
  auto* factory_ptr = factory.get();
  d3d12_video_encode_accelerator->SetEncoderFactoryForTesting(
      std::move(factory));

  auto supported_profiles =
      d3d12_video_encode_accelerator->GetSupportedProfiles();
  ASSERT_FALSE(supported_profiles.empty());
  auto config = SupportedProfileToConfig(supported_profiles.front());
  config.spatial_layers = {{
      .width = config.input_visible_size.width(),
      .height = config.input_visible_size.height(),
      .bitrate_bps = config.bitrate.target_bps(),
      .framerate = config.framerate,
      .num_of_temporal_layers = 2,
  }};
  ASSERT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config, client_.get(), media_log_->Clone())
                  .is_ok());
  WaitForEncoderTasksToComplete();

  d3d12_video_encode_accelerator->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(1000000u), 30, std::nullopt);
  WaitForEncoderTasksToComplete();

  ASSERT_EQ(factory_ptr->allocations_.size(), 1u);
  EXPECT_EQ(factory_ptr->allocations_[0].GetBitrateBps(0, 0), 600000u);
  EXPECT_EQ(factory_ptr->allocations_[0].GetBitrateBps(0, 1), 400000u);
  EXPECT_EQ(factory_ptr->allocations_[0].GetMode(), Bitrate::Mode::kConstant);
}

// The upload layout must be computed in bytes: a 10-bit plane holds two bytes
// per sample, so computing offsets from PlaneSize() samples would place the UV
// plane inside the Y plane and under-size the buffer.
TEST_F(D3D12VideoEncodeAcceleratorTest, BiPlanarUploadLayoutInBytes) {
  // NV12: one byte per sample; the 1920-byte rows align up to 2048.
  auto nv12 = GetBiPlanarUploadLayout(PIXEL_FORMAT_NV12, {1920, 1080});
  EXPECT_EQ(nv12.y_pitch, 2048u);
  EXPECT_EQ(nv12.uv_pitch, 2048u);
  EXPECT_EQ(nv12.uv_offset, 2048u * 1080u);
  EXPECT_EQ(nv12.buffer_size, 2048u * 1080u + 2048u * 540u);

  // P010LE: two bytes per sample; the 3840-byte rows are already aligned.
  auto p010 = GetBiPlanarUploadLayout(PIXEL_FORMAT_P010LE, {1920, 1080});
  EXPECT_EQ(p010.y_pitch, 3840u);
  EXPECT_EQ(p010.uv_pitch, 3840u);
  EXPECT_EQ(p010.uv_offset, 3840u * 1080u);
  EXPECT_EQ(p010.buffer_size, 3840u * 1080u + 3840u * 540u);

  // P010LE at an odd height: 3840 * 1081 is not a multiple of the 512-byte
  // footprint placement alignment, so the UV offset is rounded up.
  auto p010_odd = GetBiPlanarUploadLayout(PIXEL_FORMAT_P010LE, {1920, 1081});
  EXPECT_EQ(p010_odd.y_pitch, 3840u);
  EXPECT_EQ(p010_odd.uv_pitch, 3840u);
  EXPECT_EQ(p010_odd.uv_offset, 4151296u);
  EXPECT_EQ(p010_odd.buffer_size, 4151296u + 3840u * 541u);
}

TEST_F(D3D12VideoEncodeAcceleratorTest,
       InitializeChecksAllResolutionTiersForProfile) {
  class MultiTierDelegateFactory : public MockVideoEncoderDelegateFactory {
   public:
    VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles(
        ID3D12VideoDevice3* video_device,
        const std::vector<D3D12_VIDEO_ENCODER_CODEC>& codecs) override {
      VideoEncodeAccelerator::SupportedProfile tier_1080p(
          kSupportedProfile, gfx::Size(1920, 1080), 120, 1);
      tier_1080p.min_resolution = gfx::Size(320, 240);
      tier_1080p.scalability_modes.push_back(SVCScalabilityMode::kL1T1);
      tier_1080p.gpu_supported_pixel_formats.push_back(PIXEL_FORMAT_NV12);

      VideoEncodeAccelerator::SupportedProfile tier_4k(
          kSupportedProfile, gfx::Size(3840, 2160), 60, 1);
      tier_4k.min_resolution = gfx::Size(320, 240);
      tier_4k.scalability_modes.push_back(SVCScalabilityMode::kL1T1);
      tier_4k.gpu_supported_pixel_formats.push_back(PIXEL_FORMAT_NV12);
      return {tier_1080p, tier_4k};
    }
  };

  auto* d3d12_video_encode_accelerator =
      static_cast<D3D12VideoEncodeAccelerator*>(
          video_encode_accelerator_.get());
  // Prime with the default test factory first to confirm custom factories do
  // not share or poison the production static profile cache.
  ASSERT_EQ(d3d12_video_encode_accelerator->GetSupportedProfiles().size(), 1u);

  d3d12_video_encode_accelerator->SetEncoderFactoryForTesting(
      std::make_unique<MultiTierDelegateFactory>());

  VideoEncodeAccelerator::Config config_8k(
      PIXEL_FORMAT_NV12, gfx::Size(7680, 4320), kSupportedProfile,
      Bitrate::ConstantBitrate(300000u), 30,
      VideoEncodeAccelerator::Config::StorageType::kShmem,
      VideoEncodeAccelerator::Config::ContentType::kCamera);
  EXPECT_FALSE(d3d12_video_encode_accelerator
                   ->Initialize(config_8k, client_.get(), media_log_->Clone())
                   .is_ok());

  VideoEncodeAccelerator::Config config_4k(
      PIXEL_FORMAT_NV12, gfx::Size(3840, 2160), kSupportedProfile,
      Bitrate::ConstantBitrate(300000u), 60,
      VideoEncodeAccelerator::Config::StorageType::kShmem,
      VideoEncodeAccelerator::Config::ContentType::kCamera);
  EXPECT_CALL(*client_, NotifyErrorStatus(_)).Times(0);
  EXPECT_TRUE(d3d12_video_encode_accelerator
                  ->Initialize(config_4k, client_.get(), media_log_->Clone())
                  .is_ok());
  WaitForEncoderTasksToComplete();
  Mock::VerifyAndClearExpectations(client_.get());

  D3D12VideoEncodeAccelerator fresh_vea(mock_device_, {});
  fresh_vea.SetEncoderFactoryForTesting(
      std::make_unique<MockVideoEncoderDelegateFactory>());
  const auto fresh_profiles = fresh_vea.GetSupportedProfiles();
  ASSERT_EQ(fresh_profiles.size(), 1u);
  EXPECT_EQ(fresh_profiles[0].max_resolution, kSupportedSize);
}

}  // namespace media
