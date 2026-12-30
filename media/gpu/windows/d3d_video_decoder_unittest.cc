// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d_video_decoder.h"

#include <initguid.h>

#include <d3d11.h>
#include <d3d11_1.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/win/scoped_com_initializer.h"
#include "gpu/command_buffer/service/scheduler.h"
#include "gpu/command_buffer/service/sync_point_manager.h"
#include "media/base/decoder_buffer.h"
#include "media/base/media_log.h"
#include "media/base/media_switches.h"
#include "media/base/media_util.h"
#include "media/base/supported_types.h"
#include "media/base/test_helpers.h"
#include "media/base/win/d3d11_mocks.h"
#include "media/base/win/d3d12_mocks.h"
#include "media/base/win/d3d12_video_mocks.h"
#include "media/gpu/accelerated_video_decoder.h"
#include "media/gpu/codec_picture.h"
#include "media/gpu/test/fake_command_buffer_helper.h"
#include "media/gpu/windows/av1_guids.h"
#include "media/gpu/windows/d3d11_texture_selector.h"
#include "media/gpu/windows/d3d11_video_decoder_backend.h"
#include "media/gpu/windows/d3d12_video_decoder_backend.h"
#include "media/gpu/windows/d3d_decoder_configurator.h"
#include "media/gpu/windows/d3d_picture_buffer.h"
#include "media/gpu/windows/d3d_texture_wrapper.h"
#include "media/gpu/windows/supported_profile_helpers.h"
#include "media/media_buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::DoAll;
using ::testing::Eq;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::SetArgPointee;

namespace media {

class MockAcceleratedVideoDecoder : public AcceleratedVideoDecoder {
 public:
  MockAcceleratedVideoDecoder() = default;
  ~MockAcceleratedVideoDecoder() override = default;

  MOCK_METHOD(void,
              SetStream,
              (int32_t, scoped_refptr<DecoderBuffer>),
              (override));
  MOCK_METHOD(bool, Flush, (), (override));
  MOCK_METHOD(void, Reset, (), (override));
  MOCK_METHOD(DecodeResult, Decode, (), (override));
  MOCK_METHOD(gfx::Size, GetPicSize, (), (const, override));
  MOCK_METHOD(gfx::Rect, GetVisibleRect, (), (const, override));
  MOCK_METHOD(VideoCodecProfile, GetProfile, (), (const, override));
  MOCK_METHOD(uint8_t, GetBitDepth, (), (const, override));
  MOCK_METHOD(VideoChromaSampling, GetChromaSampling, (), (const, override));
  MOCK_METHOD(VideoColorSpace, GetVideoColorSpace, (), (const, override));
  MOCK_METHOD(size_t, GetRequiredNumOfPictures, (), (const, override));
  MOCK_METHOD(size_t, GetNumReferenceFrames, (), (const, override));
};

class FakeTexture2DWrapper final : public D3DTextureWrapper {
 public:
  FakeTexture2DWrapper() = default;
  ~FakeTexture2DWrapper() override = default;

  D3DStatus Init(scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
                 GetCommandBufferHelperCB get_helper_cb,
                 D3DTexture texture,
                 size_t array_slice,
                 scoped_refptr<D3DPictureBuffer> picture_buffer,
                 PictureBufferGPUResourceInitDoneCB
                     picture_buffer_gpu_resource_init_done_cb) override {
    return D3DStatus::Codes::kOk;
  }

  D3DStatus BeginSharedImageAccess() override { return D3DStatus::Codes::kOk; }

  D3DStatus ProcessTexture(
      scoped_refptr<gpu::ClientSharedImage>& shared_image_dest,
      scoped_refptr<gfx::D3DSharedFence> decode_fence) override {
    decode_fence_ = std::move(decode_fence);
    // Intentionally fail after recording the decode fence so that
    // D3DVideoDecoder::OutputResult doesn't proceed as if the texture
    // processing succeeded.
    return D3DStatus::Codes::kProcessTextureFailed;
  }

  const gfx::Size& GetSize() const override { return size_; }

  const scoped_refptr<gfx::D3DSharedFence>& decode_fence() const {
    return decode_fence_;
  }

 private:
  const gfx::Size size_{100, 200};
  scoped_refptr<gfx::D3DSharedFence> decode_fence_;
};

class D3DVideoDecoderTest : public ::testing::Test {
 public:
  const std::pair<uint16_t, uint16_t> LegacyIntelGPU = {0x8086, 0x102};
  const std::pair<uint16_t, uint16_t> RecentIntelGPU = {0x8086, 0x100};
  const std::pair<uint16_t, uint16_t> LegacyAMDGPU = {0x1022, 0x130f};
  const std::pair<uint16_t, uint16_t> RecentAMDGPU = {0x1022, 0x130e};

  void SetUp() override {
    // Set up some sane defaults.
    gpu_workarounds_.disable_dxgi_zero_copy_video = false;
    gpu_task_runner_ = task_environment_.GetMainThreadTaskRunner();
    gpu_scheduler_ = gpu::Scheduler::Create(&sync_point_manager_);
    fake_command_buffer_helper_ =
        base::MakeRefCounted<FakeCommandBufferHelper>(gpu_task_runner_);

    // Create a mock D3D11 device that supports 11.0.  Note that if you change
    // this, then you probably also want VideoDevice1 and friends, below.
    mock_d3d11_device_ = MakeComPtr<NiceMock<D3D11DeviceMock>>();
    ON_CALL(*mock_d3d11_device_.Get(), QueryInterface(IID_ID3D11Device, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(mock_d3d11_device_.Get()));
    ON_CALL(*mock_d3d11_device_.Get(), GetFeatureLevel)
        .WillByDefault(Return(D3D_FEATURE_LEVEL_11_0));

    mock_d3d11_device_context_ = MakeComPtr<NiceMock<D3D11DeviceContextMock>>();
    ON_CALL(*mock_d3d11_device_.Get(), GetImmediateContext(_))
        .WillByDefault(SetComPointee<0>(mock_d3d11_device_context_.Get()));

    mock_d3d11_video_device_ = MakeComPtr<NiceMock<D3D11VideoDeviceMock>>();
    ON_CALL(*mock_d3d11_device_.Get(),
            QueryInterface(IID_ID3D11VideoDevice1, _))
        .WillByDefault(
            SetComPointeeAndReturnOk<1>(mock_d3d11_video_device_.Get()));

    mock_multithreaded_ = MakeComPtr<NiceMock<D3D11MultithreadMock>>();
    ON_CALL(*mock_d3d11_device_.Get(), QueryInterface(IID_ID3D11Multithread, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(mock_multithreaded_.Get()));

    EnableDecoder(D3D11_DECODER_PROFILE_H264_VLD_NOFGT);

    mock_d3d11_video_decoder_ = MakeComPtr<D3D11VideoDecoderMock>();
    ON_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
        .WillByDefault(
            SetComPointeeAndReturnOk<2>(mock_d3d11_video_decoder_.Get()));

    mock_d3d11_video_context_ = MakeComPtr<D3D11VideoContextMock>();
    ON_CALL(*mock_d3d11_device_context_.Get(),
            QueryInterface(IID_ID3D11VideoContext1, _))
        .WillByDefault(
            SetComPointeeAndReturnOk<1>(mock_d3d11_video_context_.Get()));

    SetUpAdapters();
  }

  void SetGPUProfile(std::pair<uint16_t, uint16_t> vendor_and_gpu) {
    mock_adapter_desc_.DeviceId = static_cast<UINT>(vendor_and_gpu.second);
    mock_adapter_desc_.VendorId = static_cast<UINT>(vendor_and_gpu.first);

    ON_CALL(*mock_dxgi_adapter_.Get(), GetDesc(_))
        .WillByDefault(
            DoAll(SetArgPointee<0>(mock_adapter_desc_), Return(S_OK)));
  }

  void SetUpAdapters() {
    mock_dxgi_device_ = MakeComPtr<NiceMock<DXGIDeviceMock>>();
    ON_CALL(*mock_d3d11_device_.Get(), QueryInterface(IID_IDXGIDevice, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(mock_dxgi_device_.Get()));

    mock_dxgi_adapter_ = MakeComPtr<NiceMock<DXGIAdapterMock>>();
    ON_CALL(*mock_dxgi_device_.Get(), GetAdapter(_))
        .WillByDefault(SetComPointeeAndReturnOk<0>(mock_dxgi_adapter_.Get()));

    SetGPUProfile(RecentIntelGPU);
  }

  // Enable a decoder for the given GUID.  Only one decoder may be enabled at a
  // time.  GUIDs are things like D3D11_DECODER_PROFILE_H264_VLD_NOFGT or
  // D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0, etc.
  void EnableDecoder(GUID decoder_profile) {
    ON_CALL(*mock_d3d11_video_device_.Get(), GetVideoDecoderProfileCount())
        .WillByDefault(Return(1));

    // Note that we don't check if the guid in the config actually matches
    // |decoder_profile|.  Perhaps we should.
    ON_CALL(*mock_d3d11_video_device_.Get(), GetVideoDecoderProfile(0, _))
        .WillByDefault(DoAll(SetArgPointee<1>(decoder_profile), Return(S_OK)));

    ON_CALL(*mock_d3d11_video_device_.Get(), GetVideoDecoderConfigCount(_, _))
        .WillByDefault(DoAll(
            Invoke(this, &D3DVideoDecoderTest::GetVideoDecoderConfigCount),
            Return(S_OK)));

    video_decoder_config_.ConfigBitstreamRaw =
        decoder_profile == D3D11_DECODER_PROFILE_H264_VLD_NOFGT ? 2 : 1;

    ON_CALL(*mock_d3d11_video_device_.Get(), GetVideoDecoderConfig(_, 0, _))
        .WillByDefault(
            DoAll(SetArgPointee<2>(video_decoder_config_), Return(S_OK)));
  }

  void GetVideoDecoderConfigCount(const D3D11_VIDEO_DECODER_DESC* desc,
                                  UINT* config_count_out) {
    last_video_decoder_desc_ = *desc;
    *config_count_out = 1;
  }

  scoped_refptr<CommandBufferHelper> GetCommandBufferHelper() {
    return fake_command_buffer_helper_;
  }

  // Most recently provided video decoder desc.
  std::optional<D3D11_VIDEO_DECODER_DESC> last_video_decoder_desc_;
  D3D11_VIDEO_DECODER_CONFIG video_decoder_config_;

  void TearDown() override {
    decoder_.reset();
    // `release_mailbox_cb_` is wrapped in BindPostTaskToCurrentDefault(), which
    // posts callback destruction to `gpu_task_runner_`. Flush it so
    // `D3DVideoFrameMailboxReleaseHelper` destroys its sequence before
    // `gpu_scheduler_` is destroyed.
    base::test::TestFuture<void> flushed;
    gpu_task_runner_->PostTask(FROM_HERE, flushed.GetCallback());
    EXPECT_TRUE(flushed.Wait());
  }

  void EnableFeature(const base::Feature& feature) {
    scoped_feature_list_.emplace();
    scoped_feature_list_->InitAndEnableFeature(feature);
  }

  void DisableFeature(const base::Feature& feature) {
    scoped_feature_list_.emplace();
    scoped_feature_list_->InitAndDisableFeature(feature);
  }

  // If provided, |supported_configs| is the list of configs that will be
  // checked before init can succeed.  If one is provided, then we'll
  // use it.  Otherwise, we'll use the list that's autodetected by the
  // decoder based on the current device mock.
  void CreateDecoder(
      std::optional<D3DVideoDecoder::SupportedConfigs> supported_configs =
          std::optional<D3DVideoDecoder::SupportedConfigs>(),
      std::unique_ptr<D3DVideoDecoderBackend> backend = nullptr) {
    auto get_device_cb = base::BindRepeating(
        [](ComD3D11Device device, D3DVersion version) -> ComUnknown {
          EXPECT_EQ(version, D3DVersion::kD3D11);
          return device;
        },
        mock_d3d11_device_);

    if (!backend) {
      backend = std::make_unique<D3D11VideoDecoderBackend>();
    }

    // Autodetect the supported configs, unless it's being overridden.
    if (!supported_configs) {
      supported_configs = backend->GetSupportedVideoDecoderConfigs(
          gpu_workarounds_, get_device_cb);
    }

    // We store it in a std::unique_ptr<VideoDecoder> so that the default
    // deleter works.  The dtor is protected.
    decoder_ = base::WrapUnique<VideoDecoder>(
        d3d_decoder_raw_ = new D3DVideoDecoder(
            gpu_task_runner_, gpu_scheduler_.get(),
            std::make_unique<NullMediaLog>(), gpu_workarounds_,
            base::BindRepeating(&D3DVideoDecoderTest::GetCommandBufferHelper,
                                base::Unretained(this)),
            get_device_cb, std::move(backend), *supported_configs));
  }

  void InitializeDecoder(const VideoDecoderConfig& config,
                         bool expect_success) {
    const bool low_delay = false;
    CdmContext* cdm_context = nullptr;
    base::test::TestFuture<DecoderStatus> init_future;

    decoder_->Initialize(config, low_delay, cdm_context,
                         init_future.GetCallback(), base::DoNothing(),
                         base::DoNothing());
    ASSERT_EQ(expect_success, init_future.Get().is_ok())
        << "Unexpected initialization result: " << init_future.Get();
  }

  void SubmitBitstreamBuffer() {
    std::array<uint8_t, 1> decoder_buffer;
    EXPECT_CALL(*mock_d3d11_video_context_.Get(),
                GetDecoderBuffer(_, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, _, _))
        .WillOnce([&decoder_buffer](ID3D11VideoDecoder*,
                                    D3D11_VIDEO_DECODER_BUFFER_TYPE,
                                    UINT* buffer_size, void** buffer) {
          *buffer_size = decoder_buffer.size();
          *buffer = decoder_buffer.data();
          return S_OK;
        });
    EXPECT_CALL(*mock_d3d11_video_context_.Get(),
                ReleaseDecoderBuffer(_, D3D11_VIDEO_DECODER_BUFFER_BITSTREAM))
        .WillOnce(Return(S_OK));

    EXPECT_CALL(*mock_d3d11_video_context_.Get(), SubmitDecoderBuffers(_, 1, _))
        .WillOnce(Return(S_OK));

    const std::array<uint8_t, 1> bitstream = {0};
    EXPECT_TRUE(d3d_decoder_raw_->SubmitBitstreamBufferForTesting(bitstream));
  }

  void SetAcceleratedVideoDecoder(
      std::unique_ptr<AcceleratedVideoDecoder> decoder) {
    d3d_decoder_raw_->accelerated_video_decoder_ = std::move(decoder);
  }

  void AddPictureBuffer(scoped_refptr<D3DPictureBuffer> picture_buffer) {
    d3d_decoder_raw_->picture_buffers_.push_back(std::move(picture_buffer));
  }

  size_t GetPictureBufferCount() const {
    return d3d_decoder_raw_->picture_buffers_.size();
  }

  std::optional<base::test::ScopedFeatureList> scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;

  scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner_;

  gpu::SyncPointManager sync_point_manager_;
  std::unique_ptr<gpu::Scheduler> gpu_scheduler_;

  scoped_refptr<FakeCommandBufferHelper> fake_command_buffer_helper_;

  std::unique_ptr<VideoDecoder> decoder_;
  raw_ptr<D3DVideoDecoder, DanglingUntriaged> d3d_decoder_raw_ = nullptr;
  gpu::GpuDriverBugWorkarounds gpu_workarounds_;

  Microsoft::WRL::ComPtr<D3D11DeviceMock> mock_d3d11_device_;
  Microsoft::WRL::ComPtr<D3D11DeviceContextMock> mock_d3d11_device_context_;
  Microsoft::WRL::ComPtr<D3D11MultithreadMock> mock_multithreaded_;
  Microsoft::WRL::ComPtr<D3D11VideoDeviceMock> mock_d3d11_video_device_;
  Microsoft::WRL::ComPtr<D3D11VideoDecoderMock> mock_d3d11_video_decoder_;
  Microsoft::WRL::ComPtr<D3D11VideoContextMock> mock_d3d11_video_context_;
  Microsoft::WRL::ComPtr<DXGIDeviceMock> mock_dxgi_device_;
  Microsoft::WRL::ComPtr<DXGIAdapterMock> mock_dxgi_adapter_;

  DXGI_ADAPTER_DESC mock_adapter_desc_;

  base::win::ScopedCOMInitializer com_initializer_;
};

TEST_F(D3DVideoDecoderTest, SupportsVP9Profile0WithDecoderEnabled) {
  VideoDecoderConfig configuration = TestVideoConfig::NormalCodecProfile(
      VideoCodec::kVP9, VP9PROFILE_PROFILE0);

  EnableDecoder(D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0);
  CreateDecoder();
  InitializeDecoder(configuration, /*expect_success=*/true);
}

TEST_F(D3DVideoDecoderTest, DoesNotSupportVP9WithGPUWorkaroundDisableVPX) {
  gpu_workarounds_.disable_accelerated_vp9_decode = true;
  VideoDecoderConfig configuration = TestVideoConfig::NormalCodecProfile(
      VideoCodec::kVP9, VP9PROFILE_PROFILE0);

  EnableDecoder(D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0);
  CreateDecoder();
  InitializeDecoder(configuration, /*expect_success=*/false);
}

TEST_F(D3DVideoDecoderTest, DoesNotSupportVP9WithoutDecoderEnabled) {
  VideoDecoderConfig configuration = TestVideoConfig::NormalCodecProfile(
      VideoCodec::kVP9, VP9PROFILE_PROFILE0);

  // Enable a non-VP9 decoder.
  EnableDecoder(D3D11_DECODER_PROFILE_H264_VLD_NOFGT);  // Paranoia, not VP9.
  CreateDecoder();
  InitializeDecoder(configuration, false);
}

TEST_F(D3DVideoDecoderTest, DoesNotSupportsH264HIGH10Profile) {
  CreateDecoder();

  VideoDecoderConfig high10 = TestVideoConfig::NormalCodecProfile(
      VideoCodec::kH264, H264PROFILE_HIGH10PROFILE);

  InitializeDecoder(high10, false);
}

TEST_F(D3DVideoDecoderTest, SupportsH264WithAutodetectedConfig) {
  CreateDecoder();

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);

  InitializeDecoder(normal, true);
  // TODO(liberato): Check |last_video_decoder_desc_| for sanity.
}

TEST_F(D3DVideoDecoderTest, DoesNotSupportH264IfNoSupportedConfig) {
  // This is identical to SupportsH264, except that we initialize with an empty
  // list of supported configs.  This should match nothing.  Assuming that
  // SupportsH264WithSupportedConfig passes, then this checks that the supported
  // config check kinda works.
  // For whatever reason, Optional<SupportedConfigs>({}) results in one that
  // doesn't have a value, rather than one that has an empty vector.
  std::optional<D3DVideoDecoder::SupportedConfigs> empty_configs;
  empty_configs.emplace(std::vector<SupportedVideoDecoderConfig>());
  CreateDecoder(empty_configs);

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);

  // When the codec is built in this should fail without H264 decoding being
  // attempted. If H264 isn't built-in, we should at least attempt initialize.
  const bool expect_success = !IsDecoderBuiltInVideoCodec(VideoCodec::kH264);
  InitializeDecoder(normal, expect_success);
}

TEST_F(D3DVideoDecoderTest, DoesNotSupportEncryptedConfig) {
  CreateDecoder();
  VideoDecoderConfig encrypted_config =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);
  encrypted_config.SetIsEncrypted(true);
  InitializeDecoder(encrypted_config, false);
}

TEST_F(D3DVideoDecoderTest, WorkaroundTurnsOffDecoder) {
  //  We shouldn't be able to decode if the decoder is off via gpu workaround.
  gpu_workarounds_.disable_d3d11_video_decoder = true;
  CreateDecoder();
  InitializeDecoder(
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN),
      false);
}

TEST_F(D3DVideoDecoderTest, OutputResultSendsDecodeFenceToTextureWrapper) {
  CreateDecoder();
  InitializeDecoder(
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN),
      /*expect_success=*/true);

  auto device = MakeComPtr<NiceMock<D3D12DeviceMock>>();
  auto fence_impl = MakeComPtr<NiceMock<D3D12FenceMock>>();
  ON_CALL(*fence_impl.Get(), GetDevice(_, _))
      .WillByDefault([device](REFIID iid, void** out) {
        if (!IsEqualIID(iid, IID_ID3D12Device)) {
          return E_NOINTERFACE;
        }
        *out = device.Get();
        device->AddRef();
        return S_OK;
      });
  EXPECT_CALL(*device.Get(), CreateSharedHandle(_, _, _, _, _))
      .Times(1)
      .WillOnce([](ID3D12DeviceChild* object,
                   const SECURITY_ATTRIBUTES* attributes, DWORD access,
                   LPCWSTR name, HANDLE* handle) {
        *handle = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
        return *handle ? S_OK : HRESULT_FROM_WIN32(::GetLastError());
      });

  auto wrapper = std::make_unique<FakeTexture2DWrapper>();
  FakeTexture2DWrapper* wrapper_ptr = wrapper.get();
  const gfx::Size size = wrapper->GetSize();
  auto resource = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  auto picture_buffer = base::MakeRefCounted<D3D12PictureBufferImpl>(
      task_environment_.GetMainThreadTaskRunner(), std::move(resource),
      /*array_slice=*/0, std::move(wrapper), size, /*picture_index=*/0);

  constexpr uint64_t kFenceValue = 7;
  ID3D12Fence* fence_ptr = fence_impl.Get();
  auto decode_fence = base::MakeRefCounted<D3D12Fence>(std::move(fence_impl));
  picture_buffer->SetFenceAndValue(decode_fence, kFenceValue);

  auto picture = base::MakeRefCounted<CodecPicture>();
  EXPECT_FALSE(
      d3d_decoder_raw_->OutputResult(picture.get(), picture_buffer.get()));
  ASSERT_TRUE(wrapper_ptr->decode_fence());
  EXPECT_EQ(wrapper_ptr->decode_fence()->GetD3D12Fence().Get(), fence_ptr);
  EXPECT_EQ(wrapper_ptr->decode_fence()->GetFenceValue(), kFenceValue);

  scoped_refptr<gfx::D3DSharedFence> shared_fence = wrapper_ptr->decode_fence();
  constexpr uint64_t kNextFenceValue = 8;
  picture_buffer->SetFenceAndValue(decode_fence, kNextFenceValue);
  scoped_refptr<gpu::ClientSharedImage> shared_image;
  // The fake wrapper records the fence before intentionally failing.
  EXPECT_FALSE(picture_buffer->ProcessTexture(shared_image).is_ok());
  EXPECT_EQ(wrapper_ptr->decode_fence(), shared_fence);
  EXPECT_EQ(wrapper_ptr->decode_fence()->GetFenceValue(), kNextFenceValue);
}

TEST_F(D3DVideoDecoderTest, CanReadWithoutStalling) {
  CreateDecoder();

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);

  InitializeDecoder(normal, true);

  // Should be true prior to picture buffers being assigned.
  EXPECT_TRUE(decoder_->CanReadWithoutStalling());

  auto add_buffer = [&](size_t picture_index) {
    auto wrapper = std::make_unique<FakeTexture2DWrapper>();
    const gfx::Size size = wrapper->GetSize();
    auto texture = MakeComPtr<NiceMock<D3D11Texture2DMock>>();
    scoped_refptr<D3DPictureBuffer> picture_buffer =
        base::MakeRefCounted<D3D11PictureBufferImpl>(
            task_environment_.GetMainThreadTaskRunner(), std::move(texture),
            /*array_slice=*/0, std::move(wrapper), size, picture_index);
    AddPictureBuffer(picture_buffer);
    return picture_buffer;
  };

  auto buffer1 = add_buffer(/*picture_index=*/0);
  auto buffer2 = add_buffer(/*picture_index=*/1);
  EXPECT_TRUE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), buffer1.get());

  // One buffer held by the client still leaves the other available.
  buffer1->add_client_use();
  EXPECT_TRUE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), buffer2.get());

  // The remaining buffer held by the decoder leaves no available buffer.
  buffer2->set_in_picture_use(true);
  EXPECT_FALSE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), nullptr);

  // Releasing the client-owned buffer restores availability.
  buffer1->remove_client_use();
  EXPECT_TRUE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), buffer1.get());

  // All buffers held only by the decoder leaves no available buffer.
  buffer1->set_in_picture_use(true);
  EXPECT_FALSE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), nullptr);

  // Releasing one decoder-owned buffer restores availability.
  buffer2->set_in_picture_use(false);
  EXPECT_TRUE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), buffer2.get());

  // A buffer held by both client and decoder remains unavailable until both
  // release it.
  buffer2->add_client_use();
  buffer2->set_in_picture_use(true);
  EXPECT_FALSE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), nullptr);

  buffer2->remove_client_use();
  EXPECT_FALSE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), nullptr);

  buffer2->set_in_picture_use(false);
  EXPECT_TRUE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), buffer2.get());

  // All buffers held only by the client leaves no available buffer.
  buffer1->set_in_picture_use(false);
  buffer1->add_client_use();
  buffer2->add_client_use();
  EXPECT_FALSE(decoder_->CanReadWithoutStalling());
  EXPECT_EQ(d3d_decoder_raw_->GetPicture(), nullptr);
}

TEST_F(D3DVideoDecoderTest, SubmitsDecoderBuffers) {
  CreateDecoder();
  InitializeDecoder(
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN),
      true);

  SubmitBitstreamBuffer();
}

TEST_F(D3DVideoDecoderTest, ReinitializeWithSameCodecReusesDecoder) {
  CreateDecoder();

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);
  InitializeDecoder(normal, true);
  InitializeDecoder(normal, true);

  // Re-initializing with a different resolution of the same codec defers
  // wrapper recreation to DoDecode()'s kConfigChange handling.
  VideoDecoderConfig large = TestVideoConfig::Large(VideoCodec::kH264);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(0);
  InitializeDecoder(large, true);

  // After a failed re-initialization, a subsequent Initialize() must not reuse
  // the previous wrapper.
  VideoDecoderConfig encrypted = large;
  encrypted.SetIsEncrypted(true);
  InitializeDecoder(encrypted, false);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);
  InitializeDecoder(large, true);
}

TEST_F(D3DVideoDecoderTest, ConfigChangeClearsExistingPictureBuffers) {
  CreateDecoder();

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);
  InitializeDecoder(normal, true);

  auto install_mock_decoder = [&]() {
    auto mock_decoder =
        std::make_unique<NiceMock<MockAcceleratedVideoDecoder>>();
    ON_CALL(*mock_decoder, GetProfile())
        .WillByDefault(Return(normal.profile()));
    ON_CALL(*mock_decoder, GetPicSize())
        .WillByDefault(Return(normal.coded_size()));
    ON_CALL(*mock_decoder, GetVisibleRect())
        .WillByDefault(Return(normal.visible_rect()));
    ON_CALL(*mock_decoder, GetBitDepth()).WillByDefault(Return(8u));
    ON_CALL(*mock_decoder, GetChromaSampling())
        .WillByDefault(Return(VideoChromaSampling::k420));
    ON_CALL(*mock_decoder, GetVideoColorSpace())
        .WillByDefault(Return(normal.color_space_info()));
    MockAcceleratedVideoDecoder* raw = mock_decoder.get();
    SetAcceleratedVideoDecoder(std::move(mock_decoder));
    return raw;
  };

  // Initial kConfigChange when picture_buffers_ is empty should not recreate
  // the wrapper.
  MockAcceleratedVideoDecoder* mock_decoder = install_mock_decoder();
  EXPECT_CALL(*mock_decoder, Decode())
      .WillOnce(Return(AcceleratedVideoDecoder::kConfigChange))
      .WillOnce(Return(AcceleratedVideoDecoder::kRanOutOfStreamData));
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(0);

  const std::array<uint8_t, 1> bitstream = {1};
  base::test::TestFuture<DecoderStatus> decode_future1;
  decoder_->Decode(DecoderBuffer::CopyFrom(bitstream),
                   decode_future1.GetCallback());
  EXPECT_TRUE(decode_future1.Get().is_ok());

  // Simulate picture buffers allocated during the first decode session and
  // retained across a subsequent Initialize() (e.g. after flush()).
  auto wrapper = std::make_unique<FakeTexture2DWrapper>();
  const gfx::Size size = wrapper->GetSize();
  auto resource = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  AddPictureBuffer(base::MakeRefCounted<D3D12PictureBufferImpl>(
      task_environment_.GetMainThreadTaskRunner(), std::move(resource),
      /*array_slice=*/0, std::move(wrapper), size, /*picture_index=*/0));

  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(0);
  InitializeDecoder(normal, true);
  EXPECT_EQ(GetPictureBufferCount(), 1u);

  // Decoding after re-initialization emits kConfigChange while picture_buffers_
  // is non-empty, which must recreate the wrapper and clear picture_buffers_
  // so buffers held by the client from prior sessions do not starve decoding.
  mock_decoder = install_mock_decoder();
  EXPECT_CALL(*mock_decoder, Decode())
      .WillOnce(Return(AcceleratedVideoDecoder::kConfigChange))
      .WillOnce(Return(AcceleratedVideoDecoder::kRanOutOfStreamData));
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);

  base::test::TestFuture<DecoderStatus> decode_future2;
  decoder_->Decode(DecoderBuffer::CopyFrom(bitstream),
                   decode_future2.GetCallback());
  EXPECT_TRUE(decode_future2.Get().is_ok());
  EXPECT_EQ(GetPictureBufferCount(), 0u);
}

TEST_F(D3DVideoDecoderTest,
       RecreateDecoderFlushesContextBeforeCreatingNewDecoder) {
  CreateDecoder();

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);
  InitializeDecoder(normal, true);

  auto wrapper = std::make_unique<FakeTexture2DWrapper>();
  const gfx::Size size = wrapper->GetSize();
  auto texture = MakeComPtr<NiceMock<D3D11Texture2DMock>>();
  AddPictureBuffer(base::MakeRefCounted<D3D11PictureBufferImpl>(
      task_environment_.GetMainThreadTaskRunner(), std::move(texture),
      /*array_slice=*/0, std::move(wrapper), size, /*picture_index=*/0));

  VideoDecoderConfig large = TestVideoConfig::Large(VideoCodec::kH264);
  InitializeDecoder(large, true);

  auto mock_decoder = std::make_unique<NiceMock<MockAcceleratedVideoDecoder>>();
  ON_CALL(*mock_decoder, GetProfile()).WillByDefault(Return(large.profile()));
  ON_CALL(*mock_decoder, GetPicSize())
      .WillByDefault(Return(large.coded_size()));
  ON_CALL(*mock_decoder, GetVisibleRect())
      .WillByDefault(Return(large.visible_rect()));
  ON_CALL(*mock_decoder, GetBitDepth()).WillByDefault(Return(8u));
  ON_CALL(*mock_decoder, GetChromaSampling())
      .WillByDefault(Return(VideoChromaSampling::k420));
  ON_CALL(*mock_decoder, GetVideoColorSpace())
      .WillByDefault(Return(large.color_space_info()));
  EXPECT_CALL(*mock_decoder, Decode())
      .WillOnce(Return(AcceleratedVideoDecoder::kConfigChange))
      .WillOnce(Return(AcceleratedVideoDecoder::kRanOutOfStreamData));
  SetAcceleratedVideoDecoder(std::move(mock_decoder));

  {
    InSequence s;
    EXPECT_CALL(*mock_d3d11_device_context_.Get(), Flush()).Times(1);
    EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
        .Times(1);
  }

  const std::array<uint8_t, 1> bitstream = {1};
  base::test::TestFuture<DecoderStatus> decode_future;
  decoder_->Decode(DecoderBuffer::CopyFrom(bitstream),
                   decode_future.GetCallback());
  EXPECT_TRUE(decode_future.Get().is_ok());
  EXPECT_EQ(GetPictureBufferCount(), 0u);
  Mock::VerifyAndClearExpectations(mock_d3d11_device_context_.Get());
}

TEST_F(D3DVideoDecoderTest,
       InitialConfigChangeWithoutPictureBuffersDoesNotFlushContext) {
  CreateDecoder();

  VideoDecoderConfig normal =
      TestVideoConfig::NormalCodecProfile(VideoCodec::kH264, H264PROFILE_MAIN);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);
  InitializeDecoder(normal, true);
  EXPECT_EQ(GetPictureBufferCount(), 0u);

  VideoDecoderConfig large = TestVideoConfig::Large(VideoCodec::kH264);
  auto mock_decoder = std::make_unique<NiceMock<MockAcceleratedVideoDecoder>>();
  ON_CALL(*mock_decoder, GetProfile()).WillByDefault(Return(large.profile()));
  ON_CALL(*mock_decoder, GetPicSize())
      .WillByDefault(Return(large.coded_size()));
  ON_CALL(*mock_decoder, GetVisibleRect())
      .WillByDefault(Return(large.visible_rect()));
  ON_CALL(*mock_decoder, GetBitDepth()).WillByDefault(Return(8u));
  ON_CALL(*mock_decoder, GetChromaSampling())
      .WillByDefault(Return(VideoChromaSampling::k420));
  ON_CALL(*mock_decoder, GetVideoColorSpace())
      .WillByDefault(Return(large.color_space_info()));
  EXPECT_CALL(*mock_decoder, Decode())
      .WillOnce(Return(AcceleratedVideoDecoder::kConfigChange))
      .WillOnce(Return(AcceleratedVideoDecoder::kRanOutOfStreamData));
  SetAcceleratedVideoDecoder(std::move(mock_decoder));

  EXPECT_CALL(*mock_d3d11_device_context_.Get(), Flush()).Times(0);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoDecoder(_, _, _))
      .Times(1);

  const std::array<uint8_t, 1> bitstream = {1};
  base::test::TestFuture<DecoderStatus> decode_future;
  decoder_->Decode(DecoderBuffer::CopyFrom(bitstream),
                   decode_future.GetCallback());
  EXPECT_TRUE(decode_future.Get().is_ok());
  Mock::VerifyAndClearExpectations(mock_d3d11_device_context_.Get());
}

TEST(D3D12VideoDecoderBackendTest, ReportsD3D12DecoderType) {
  D3D12VideoDecoderBackend backend;
  EXPECT_EQ(backend.GetDecoderType(), VideoDecoderType::kD3D12);
}

TEST(D3D12VideoDecoderBackendTest, NoDeviceHasNoSupportedConfigs) {
  D3D12VideoDecoderBackend backend;
  gpu::GpuDriverBugWorkarounds workarounds;
  auto get_device_cb =
      base::BindRepeating([](D3DVersion) -> ComUnknown { return nullptr; });

  EXPECT_TRUE(
      backend.GetSupportedVideoDecoderConfigs(workarounds, get_device_cb)
          .empty());
}

TEST(D3D12VideoDecoderBackendTest, WorkaroundsDisableSupportedConfigs) {
  D3D12VideoDecoderBackend backend;
  base::MockCallback<GetD3DDeviceCB> get_device_cb;
  EXPECT_CALL(get_device_cb, Run(_)).Times(0);

  gpu::GpuDriverBugWorkarounds workarounds;
  workarounds.disable_dxgi_zero_copy_video = true;
  EXPECT_TRUE(
      backend.GetSupportedVideoDecoderConfigs(workarounds, get_device_cb.Get())
          .empty());

  workarounds.disable_dxgi_zero_copy_video = false;
  workarounds.disable_d3d11_video_decoder = true;
  EXPECT_TRUE(
      backend.GetSupportedVideoDecoderConfigs(workarounds, get_device_cb.Get())
          .empty());
}

TEST(D3D12VideoDecoderBackendTest, AcquireDeviceResourcesRejectsMissingDevice) {
  D3D12VideoDecoderBackend backend;
  auto get_device_cb =
      base::BindRepeating([](D3DVersion) -> ComUnknown { return nullptr; });

  EXPECT_EQ(backend.AcquireDeviceResources(get_device_cb).code(),
            D3DStatus::Codes::kUnsupportedFeatureLevel);
}

TEST(D3D12VideoDecoderBackendTest, ExcludesProfilesRequiringFormatConversion) {
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPlatformHEVCDecoderSupport);
#endif

  auto device = MakeComPtr<NiceMock<D3D12DeviceMock>>();
  auto video_device = MakeComPtr<NiceMock<D3D12VideoDevice3Mock>>();
  ON_CALL(*device.Get(), QueryInterface(IID_ID3D12Device, _))
      .WillByDefault(SetComPointeeAndReturnOk<1>(device.Get()));
  ON_CALL(*device.Get(), QueryInterface(__uuidof(ID3D12VideoDevice), _))
      .WillByDefault(SetComPointeeAndReturnOk<1>(video_device.Get()));
  ON_CALL(*video_device.Get(), QueryInterface(_, _))
      .WillByDefault(Return(E_NOINTERFACE));

  std::vector<GUID> reported_profiles = {
      DXVA_ModeAV1_VLD_Profile0,           DXVA_ModeAV1_VLD_Profile1,
      DXVA_ModeAV1_VLD_Profile2,
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
      D3D11_DECODER_PROFILE_HEVC_VLD_MAIN, DXVA_ModeHEVC_VLD_Main10_444,
#endif
  };
  ON_CALL(*video_device.Get(), CheckFeatureSupport(_, _, _))
      .WillByDefault([&](D3D12_FEATURE_VIDEO feature, void* data,
                         UINT /*data_size*/) -> HRESULT {
        if (feature == D3D12_FEATURE_VIDEO_DECODE_PROFILE_COUNT) {
          static_cast<D3D12_FEATURE_DATA_VIDEO_DECODE_PROFILE_COUNT*>(data)
              ->ProfileCount = static_cast<UINT>(reported_profiles.size());
          return S_OK;
        }
        if (feature == D3D12_FEATURE_VIDEO_DECODE_PROFILES) {
          auto* profiles =
              static_cast<D3D12_FEATURE_DATA_VIDEO_DECODE_PROFILES*>(data);
          UNSAFE_TODO(base::span(profiles->pProfiles, profiles->ProfileCount))
              .copy_from(reported_profiles);
          return S_OK;
        }
        if (feature == D3D12_FEATURE_VIDEO_DECODE_SUPPORT) {
          static_cast<D3D12_FEATURE_DATA_VIDEO_DECODE_SUPPORT*>(data)
              ->SupportFlags = D3D12_VIDEO_DECODE_SUPPORT_FLAG_SUPPORTED;
          return S_OK;
        }
        return E_NOTIMPL;
      });

  D3D12VideoDecoderBackend backend;
  gpu::GpuDriverBugWorkarounds workarounds;
  auto configs = backend.GetSupportedVideoDecoderConfigs(
      workarounds,
      base::BindRepeating(
          [](ComD3D12Device d3d12_device, D3DVersion version) -> ComUnknown {
            EXPECT_EQ(version, D3DVersion::kD3D12);
            return d3d12_device;
          },
          device));

  auto has_profile = [&](VideoCodecProfile profile) {
    return std::ranges::any_of(configs, [profile](const auto& config) {
      return config.profile_min <= profile && profile <= config.profile_max;
    });
  };
  EXPECT_TRUE(has_profile(AV1PROFILE_PROFILE_MAIN));
  EXPECT_FALSE(has_profile(AV1PROFILE_PROFILE_HIGH));
  EXPECT_FALSE(has_profile(AV1PROFILE_PROFILE_PRO));
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
  EXPECT_TRUE(has_profile(HEVCPROFILE_MAIN));
  EXPECT_FALSE(has_profile(HEVCPROFILE_REXT));
#endif
}

TEST(D3D12VideoDecoderBackendTest, CreateTextureSelectorAcceptsNv12AndP010) {
  D3D12VideoDecoderBackend backend;
  gpu::GpuDriverBugWorkarounds workarounds;
  NullMediaLog media_log;
  VideoDecoderConfig config = TestVideoConfig::Normal(VideoCodec::kAV1);

  D3DDecoderConfigurator nv12_configurator(DXGI_FORMAT_NV12, GUID_NULL);
  auto nv12_selector =
      backend.CreateTextureSelector(&nv12_configurator, config, workarounds,
                                    /*use_shared_handle=*/true, &media_log);
  ASSERT_TRUE(nv12_selector.has_value());
  EXPECT_EQ(nv12_selector.value()->PixelFormat(), PIXEL_FORMAT_NV12);
  EXPECT_EQ(nv12_selector.value()->OutputSharedImageFormat(),
            viz::MultiPlaneFormat::kNV12);
  EXPECT_FALSE(nv12_selector.value()->WillCopyForTesting());

  D3DDecoderConfigurator p010_configurator(DXGI_FORMAT_P010, GUID_NULL);
  auto p010_selector =
      backend.CreateTextureSelector(&p010_configurator, config, workarounds,
                                    /*use_shared_handle=*/true, &media_log);
  ASSERT_TRUE(p010_selector.has_value());
  EXPECT_EQ(p010_selector.value()->PixelFormat(), PIXEL_FORMAT_P010LE);
  EXPECT_EQ(p010_selector.value()->OutputSharedImageFormat(),
            viz::MultiPlaneFormat::kP010);
  EXPECT_FALSE(p010_selector.value()->WillCopyForTesting());
}

TEST(D3D12VideoDecoderBackendTest,
     CreateTextureSelectorRejectsFormatsRequiringConversion) {
  D3D12VideoDecoderBackend backend;
  gpu::GpuDriverBugWorkarounds workarounds;
  NullMediaLog media_log;
  VideoDecoderConfig config = TestVideoConfig::Normal(VideoCodec::kAV1);

  for (DXGI_FORMAT format : {DXGI_FORMAT_AYUV, DXGI_FORMAT_YUY2,
                             DXGI_FORMAT_Y410, DXGI_FORMAT_P016}) {
    D3DDecoderConfigurator configurator(format, GUID_NULL);
    auto selector =
        backend.CreateTextureSelector(&configurator, config, workarounds,
                                      /*use_shared_handle=*/true, &media_log);
    ASSERT_FALSE(selector.has_value());
    EXPECT_EQ(selector.error().code(),
              D3DStatus::Codes::kCreateTextureSelectorFailed);
  }
}

TEST(D3D12VideoDecoderBackendTest,
     CreateTextureSelectorRejectsDisabledZeroCopy) {
  D3D12VideoDecoderBackend backend;
  gpu::GpuDriverBugWorkarounds workarounds;
  workarounds.disable_dxgi_zero_copy_video = true;
  NullMediaLog media_log;
  VideoDecoderConfig config = TestVideoConfig::Normal(VideoCodec::kAV1);

  D3DDecoderConfigurator configurator(DXGI_FORMAT_NV12, GUID_NULL);
  auto selector =
      backend.CreateTextureSelector(&configurator, config, workarounds,
                                    /*use_shared_handle=*/true, &media_log);
  ASSERT_FALSE(selector.has_value());
  EXPECT_EQ(selector.error().code(),
            D3DStatus::Codes::kCreateTextureSelectorFailed);
}

class D3D12VideoDecoderDeviceResourcesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    EXPECT_CALL(*device_.Get(), QueryInterface(IID_ID3D12Device, _))
        .WillRepeatedly(SetComPointeeAndReturnOk<1>(device_.Get()));
  }

  D3DStatus AcquireDeviceResources() {
    return backend_.AcquireDeviceResources(base::BindRepeating(
        [](ComD3D12Device device, D3DVersion) -> ComUnknown { return device; },
        device_));
  }

  Microsoft::WRL::ComPtr<D3D12DeviceMock> device_ =
      MakeComPtr<NiceMock<D3D12DeviceMock>>();
  ComD3D12VideoDevice video_device_ =
      MakeComPtr<NiceMock<D3D12VideoDevice3Mock>>();
  D3D12VideoDecoderBackend backend_;
};

TEST_F(D3D12VideoDecoderDeviceResourcesTest, RejectsDeviceWithoutVideoSupport) {
  EXPECT_CALL(*device_.Get(), QueryInterface(__uuidof(ID3D12VideoDevice), _))
      .WillOnce(Return(E_NOINTERFACE));
  EXPECT_CALL(*device_.Get(), CreateCommandQueue(_, _, _)).Times(0);

  EXPECT_EQ(AcquireDeviceResources().code(),
            D3DStatus::Codes::kFailedToGetVideoDevice);
}

TEST_F(D3D12VideoDecoderDeviceResourcesTest, ReportsCommandQueueFailure) {
  EXPECT_CALL(*device_.Get(), QueryInterface(__uuidof(ID3D12VideoDevice), _))
      .WillOnce(SetComPointeeAndReturnOk<1>(video_device_.Get()));
  EXPECT_CALL(*device_.Get(), CreateCommandQueue(_, _, _))
      .WillOnce(Return(E_FAIL));

  EXPECT_EQ(AcquireDeviceResources().code(),
            D3DStatus::Codes::kFailedToGetDeviceContext);
}

TEST_F(D3D12VideoDecoderDeviceResourcesTest, ReusesResourcesForSameDevice) {
  auto command_queue = MakeComPtr<NiceMock<D3D12CommandQueueMock>>();
  EXPECT_CALL(*device_.Get(), QueryInterface(__uuidof(ID3D12VideoDevice), _))
      .WillOnce(SetComPointeeAndReturnOk<1>(video_device_.Get()));
  EXPECT_CALL(*device_.Get(), CreateCommandQueue(_, _, _))
      .WillOnce(SetComPointeeAndReturnOk<2>(command_queue.Get()));

  ASSERT_TRUE(AcquireDeviceResources().is_ok());
  EXPECT_TRUE(AcquireDeviceResources().is_ok());
}

class MockD3DTextureWrapper : public D3DTextureWrapper {
 public:
  MOCK_METHOD(D3DStatus,
              Init,
              (scoped_refptr<base::SingleThreadTaskRunner>,
               GetCommandBufferHelperCB,
               D3DTexture,
               size_t,
               scoped_refptr<D3DPictureBuffer>,
               PictureBufferGPUResourceInitDoneCB),
              (override));
  MOCK_METHOD(D3DStatus, BeginSharedImageAccess, (), (override));
  MOCK_METHOD(D3DStatus,
              ProcessTexture,
              (scoped_refptr<gpu::ClientSharedImage>&,
               scoped_refptr<gfx::D3DSharedFence>),
              (override));
  MOCK_METHOD(const gfx::Size&, GetSize, (), (const, override));
};

class D3D12PictureBufferCreationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(*device_.Get(), QueryInterface(IID_ID3D12Device, _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(device_.Get()));
    ON_CALL(*device_.Get(), QueryInterface(__uuidof(ID3D12VideoDevice), _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(video_device_.Get()));
    ON_CALL(*device_.Get(), CreateCommandQueue(_, _, _))
        .WillByDefault(SetComPointeeAndReturnOk<2>(command_queue_.Get()));
    ASSERT_TRUE(
        backend_
            .AcquireDeviceResources(base::BindRepeating(
                [](ComD3D12Device device, D3DVersion version) -> ComUnknown {
                  EXPECT_EQ(version, D3DVersion::kD3D12);
                  return device;
                },
                device_))
            .is_ok());
    ON_CALL(*device_.Get(), CreateCommittedResource)
        .WillByDefault(SetComPointeeAndReturnOk<6>(resource_.Get()));
  }

  base::expected<scoped_refptr<D3DPictureBuffer>, D3DStatus>
  CreatePictureBuffer(std::unique_ptr<D3DTextureWrapper> wrapper) {
    D3DDecoderConfigurator configurator(DXGI_FORMAT_NV12, GUID_NULL, size_,
                                        /*supports_swap_chain=*/false);
    auto task_runner = task_environment_.GetMainThreadTaskRunner();
    return backend_.CreateAndInitPictureBuffer(
        size_, /*array_size=*/1, /*array_slice=*/0, /*picture_index=*/3,
        /*use_single_video_decoder_texture=*/true, std::move(wrapper),
        &configurator, /*texture_selector=*/nullptr, task_runner, task_runner,
        GetCommandBufferHelperCB(), &media_log_,
        base::BindOnce([](scoped_refptr<D3DPictureBuffer> picture_buffer) {
          picture_buffer->remove_client_use();
        }));
  }

  base::test::TaskEnvironment task_environment_;
  const gfx::Size size_{100, 200};
  Microsoft::WRL::ComPtr<D3D12DeviceMock> device_ =
      MakeComPtr<NiceMock<D3D12DeviceMock>>();
  ComD3D12VideoDevice video_device_ =
      MakeComPtr<NiceMock<D3D12VideoDevice3Mock>>();
  ComD3D12CommandQueue command_queue_ =
      MakeComPtr<NiceMock<D3D12CommandQueueMock>>();
  ComD3D12Resource resource_ = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  D3D12VideoDecoderBackend backend_;
  NullMediaLog media_log_;
};

TEST_F(D3D12PictureBufferCreationTest, InitializesNativeResourceBeforeReuse) {
  EXPECT_CALL(*device_.Get(), CreateCommittedResource(_, _, _, _, _, _, _))
      .WillOnce([&](const D3D12_HEAP_PROPERTIES* heap, D3D12_HEAP_FLAGS flags,
                    const D3D12_RESOURCE_DESC* desc,
                    D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE*,
                    REFIID iid, void** resource) {
        EXPECT_EQ(heap->Type, D3D12_HEAP_TYPE_DEFAULT);
        EXPECT_EQ(flags, D3D12_HEAP_FLAG_SHARED);
        EXPECT_EQ(desc->Width, static_cast<UINT64>(size_.width()));
        EXPECT_EQ(desc->Height, static_cast<UINT>(size_.height()));
        EXPECT_EQ(desc->DepthOrArraySize, 1u);
        EXPECT_EQ(desc->Format, DXGI_FORMAT_NV12);
        EXPECT_EQ(desc->Flags, D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS);
        EXPECT_EQ(state, D3D12_RESOURCE_STATE_COMMON);
        return resource_.CopyTo(iid, resource);
      });
  auto wrapper = std::make_unique<MockD3DTextureWrapper>();
  base::OnceClosure finish_init;
  EXPECT_CALL(*wrapper, Init(_, _, _, 0, _, _))
      .WillOnce(
          [&](auto, auto, D3DTextureWrapper::D3DTexture texture,
              size_t /*array_slice*/,
              scoped_refptr<D3DPictureBuffer> picture_buffer,
              D3DTextureWrapper::PictureBufferGPUResourceInitDoneCB done) {
            EXPECT_EQ(std::get<ComD3D12Resource>(texture).Get(),
                      resource_.Get());
            EXPECT_TRUE(picture_buffer->in_client_use());
            finish_init =
                base::BindOnce(std::move(done), std::move(picture_buffer));
            return D3DStatus::Codes::kOk;
          });
  EXPECT_CALL(*wrapper, BeginSharedImageAccess())
      .WillOnce(Return(D3DStatus::Codes::kProcessTextureFailed));

  auto result = CreatePictureBuffer(std::move(wrapper));
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result.value()->in_client_use());
  EXPECT_EQ(result.value()->picture_index(), 3u);
  EXPECT_EQ(result.value()->size(), size_);
  auto resource = result.value()->GetOrCreateD3D12Resource(device_.Get());
  ASSERT_TRUE(resource.has_value());
  EXPECT_EQ(resource.value(), resource_.Get());
  std::move(finish_init).Run();
  EXPECT_FALSE(result.value()->in_client_use());
  EXPECT_EQ(result.value()->BeginSharedImageAccess().code(),
            D3DStatus::Codes::kProcessTextureFailed);
}

TEST_F(D3D12PictureBufferCreationTest, ReportsAllocationFailure) {
  EXPECT_CALL(*device_.Get(), CreateCommittedResource(_, _, _, _, _, _, _))
      .WillOnce(Return(E_OUTOFMEMORY));
  auto wrapper = std::make_unique<MockD3DTextureWrapper>();
  EXPECT_CALL(*wrapper, Init(_, _, _, _, _, _)).Times(0);

  auto result = CreatePictureBuffer(std::move(wrapper));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(),
            D3DStatus::Codes::kCreateDecoderOutputTextureFailed);
}

TEST_F(D3D12PictureBufferCreationTest, ReportsInitializationFailure) {
  auto wrapper = std::make_unique<MockD3DTextureWrapper>();
  base::OnceClosure finish_init;
  EXPECT_CALL(*wrapper, Init(_, _, _, _, _, _))
      .WillOnce(
          [&](auto, auto, auto, size_t /*array_slice*/,
              scoped_refptr<D3DPictureBuffer> picture_buffer,
              D3DTextureWrapper::PictureBufferGPUResourceInitDoneCB done) {
            finish_init =
                base::BindOnce(std::move(done), std::move(picture_buffer));
            return D3DStatus::Codes::kProcessTextureFailed;
          });

  auto result = CreatePictureBuffer(std::move(wrapper));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), D3DStatus::Codes::kProcessTextureFailed);
  std::move(finish_init).Run();
}

}  // namespace media
