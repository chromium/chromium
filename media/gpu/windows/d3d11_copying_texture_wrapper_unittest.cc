// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d11_copying_texture_wrapper.h"

#include <string.h>

#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "media/base/win/d3d11_mocks.h"
#include "media/gpu/windows/d3d11_video_processor_proxy.h"
#include "media/gpu/windows/d3d_picture_buffer.h"
#include "media/gpu/windows/d3d_texture_wrapper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/color_space_win.h"
#include "ui/gfx/win/d3d_shared_fence.h"

using ::testing::_;
using ::testing::Bool;
using ::testing::Combine;
using ::testing::InSequence;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::Values;

namespace media {

class MockVideoProcessorProxy : public VideoProcessorProxy {
 public:
  MockVideoProcessorProxy()
      : VideoProcessorProxy(MakeComPtr<D3D11VideoDeviceMock>(), nullptr) {}

  D3DStatus Init(uint32_t width, uint32_t height) override {
    return MockInit(width, height);
  }

  HRESULT CreateVideoProcessorOutputView(
      ID3D11Texture2D* output_texture,
      D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC* output_view_descriptor,
      ID3D11VideoProcessorOutputView** output_view) override {
    return MockCreateVideoProcessorOutputView();
  }

  HRESULT CreateVideoProcessorInputView(
      ID3D11Texture2D* input_texture,
      D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC* input_view_descriptor,
      ID3D11VideoProcessorInputView** input_view) override {
    last_input_texture_ = input_texture;
    last_input_array_slice_ = input_view_descriptor->Texture2D.ArraySlice;
    return MockCreateVideoProcessorInputView();
  }

  void SetStreamColorSpace(DXGI_COLOR_SPACE_TYPE color_space) override {
    last_stream_color_space_ = color_space;
  }

  void SetOutputColorSpace(DXGI_COLOR_SPACE_TYPE color_space) override {
    last_output_color_space_ = color_space;
  }

  HRESULT VideoProcessorBlt(ID3D11VideoProcessorOutputView* output_view,
                            UINT output_frameno,
                            UINT stream_count,
                            D3D11_VIDEO_PROCESSOR_STREAM* streams) override {
    return MockVideoProcessorBlt();
  }

  MOCK_METHOD2(MockInit, D3DStatus(uint32_t, uint32_t));
  MOCK_METHOD0(MockCreateVideoProcessorOutputView, HRESULT());
  MOCK_METHOD0(MockCreateVideoProcessorInputView, HRESULT());
  MOCK_METHOD0(MockVideoProcessorBlt, HRESULT());

  // Most recent arguments to SetStream/OutputColorSpace()/etc.
  std::optional<DXGI_COLOR_SPACE_TYPE> last_stream_color_space_;
  std::optional<DXGI_COLOR_SPACE_TYPE> last_output_color_space_;
  ComD3D11Texture2D last_input_texture_;
  UINT last_input_array_slice_ = 0;

 private:
  ~MockVideoProcessorProxy() override = default;
};

class MockTexture2DWrapper : public D3DTextureWrapper {
 public:
  MockTexture2DWrapper() = default;

  MOCK_METHOD(D3DStatus,
              Init,
              (scoped_refptr<base::SingleThreadTaskRunner>,
               GetCommandBufferHelperCB,
               D3DTexture,
               size_t,
               scoped_refptr<D3DPictureBuffer>,
               PictureBufferGPUResourceInitDoneCB),
              (override));

  D3DStatus ProcessTexture(
      scoped_refptr<gpu::ClientSharedImage>& shared_image_dest,
      scoped_refptr<gfx::D3DSharedFence>) override {
    return MockProcessTexture();
  }

  D3DStatus BeginSharedImageAccess() override {
    return MockBeginSharedImageAccess();
  }

  const gfx::Size& GetSize() const override { return size_; }

  MOCK_METHOD0(MockProcessTexture, D3DStatus());
  MOCK_METHOD0(MockBeginSharedImageAccess, D3DStatus());

  gfx::Size size_;
};

CommandBufferHelperPtr UselessHelper() {
  return nullptr;
}

GetCommandBufferHelperCB CreateMockHelperCB() {
  return base::BindRepeating(&UselessHelper);
}

namespace {

scoped_refptr<D3DPictureBuffer> CreatePictureBuffer(
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    ComD3D11Texture2D texture,
    size_t array_slice = 0) {
  return base::MakeRefCounted<D3D11PictureBufferImpl>(
      std::move(task_runner), std::move(texture), array_slice,
      /*texture_wrapper=*/nullptr, gfx::Size(), /*picture_index=*/0);
}

}  // namespace

class D3D11CopyingTexture2DWrapperTest
    : public ::testing::TestWithParam<
          std::tuple<HRESULT, HRESULT, HRESULT, bool, bool, bool, bool>> {
 public:
#define FIELD(TYPE, NAME, INDEX) \
  TYPE Get##NAME() { return std::get<INDEX>(GetParam()); }
  FIELD(HRESULT, CreateVideoProcessorOutputView, 0)
  FIELD(HRESULT, CreateVideoProcessorInputView, 1)
  FIELD(HRESULT, VideoProcessorBlt, 2)
  FIELD(bool, ProcessorProxyInit, 3)
  FIELD(bool, TextureWrapperInit, 4)
  FIELD(bool, ProcessTexture, 5)
  FIELD(bool, PassthroughColorSpace, 6)
#undef FIELD

  void SetUp() override {
    gpu_task_runner_ = task_environment_.GetMainThreadTaskRunner();
  }

  scoped_refptr<MockVideoProcessorProxy> ExpectProcessorProxy() {
    auto result = base::MakeRefCounted<MockVideoProcessorProxy>();
    ON_CALL(*result.get(), MockInit(_, _))
        .WillByDefault(
            Return(GetProcessorProxyInit()
                       ? D3DStatus::Codes::kOk
                       : D3DStatus::Codes::kCreateVideoProcessorFailed));

    ON_CALL(*result.get(), MockCreateVideoProcessorOutputView())
        .WillByDefault(Return(GetCreateVideoProcessorOutputView()));

    ON_CALL(*result.get(), MockCreateVideoProcessorInputView())
        .WillByDefault(Return(GetCreateVideoProcessorInputView()));

    ON_CALL(*result.get(), MockVideoProcessorBlt())
        .WillByDefault(Return(GetVideoProcessorBlt()));

    return result;
  }

  std::unique_ptr<MockTexture2DWrapper> ExpectTextureWrapper() {
    auto result = std::make_unique<MockTexture2DWrapper>();

    ON_CALL(*result.get(), Init(_, _, _, _, _, _))
        .WillByDefault(
            Return(GetTextureWrapperInit()
                       ? D3DStatus::Codes::kOk
                       : D3DStatus::Codes::kCreateVideoProcessorFailed));

    ON_CALL(*result.get(), MockProcessTexture())
        .WillByDefault(Return(
            GetProcessTexture()
                ? D3DStatus::Codes::kOk
                : D3DStatus::Codes::kCreateVideoProcessorOutputViewFailed));

    return result;
  }

  bool InitSucceeds() {
    return GetProcessorProxyInit() && GetTextureWrapperInit();
  }

  bool ProcessTextureSucceeds() {
    return GetProcessTexture() &&
           SUCCEEDED(GetCreateVideoProcessorOutputView()) &&
           SUCCEEDED(GetCreateVideoProcessorInputView()) &&
           SUCCEEDED(GetVideoProcessorBlt());
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner_;
};

INSTANTIATE_TEST_SUITE_P(CopyingTexture2DWrapperTest,
                         D3D11CopyingTexture2DWrapperTest,
                         Combine(Values(S_OK, E_FAIL),
                                 Values(S_OK, E_FAIL),
                                 Values(S_OK, E_FAIL),
                                 Bool(),
                                 Bool(),
                                 Bool(),
                                 Bool()));

// For ever potential return value combination for the D3D11VideoProcessor,
// make sure that any failures result in a total failure.
TEST_P(D3D11CopyingTexture2DWrapperTest,
       CopyingTextureWrapperProcessesCorrectly) {
  gfx::Size size;
  auto processor = ExpectProcessorProxy();
  MockVideoProcessorProxy* processor_raw = processor.get();
  auto texture_wrapper = ExpectTextureWrapper();
  MockTexture2DWrapper* texture_wrapper_raw = texture_wrapper.get();
  auto input_texture = MakeComPtr<NiceMock<D3D11Texture2DMock>>();
  auto output_texture = MakeComPtr<NiceMock<D3D11Texture2DMock>>();
  constexpr size_t kArraySlice = 3;
  auto picture_buffer =
      CreatePictureBuffer(gpu_task_runner_, input_texture, kArraySlice);
  EXPECT_CALL(
      *texture_wrapper_raw,
      Init(gpu_task_runner_, _,
           D3DTextureWrapper::D3DTexture(ComD3D11Texture2D(output_texture)), 0,
           picture_buffer, _))
      .Times(GetProcessorProxyInit() ? 1 : 0);
  gfx::ColorSpace input_color_space = gfx::ColorSpace::CreateSRGBLinear();
  gfx::ColorSpace output_color_space = gfx::ColorSpace::CreateHDR10();
  auto wrapper = std::make_unique<CopyingTexture2DWrapper>(
      size, input_color_space, output_color_space, std::move(texture_wrapper),
      processor, output_texture, gpu::GpuDriverBugWorkarounds());

  scoped_refptr<gpu::ClientSharedImage> shared_image;
  EXPECT_EQ(
      wrapper
          ->Init(gpu_task_runner_, CreateMockHelperCB(),
                 ComD3D11Texture2D(input_texture), kArraySlice, picture_buffer,
                 /*picture_buffer_gpu_resource_init_done_cb=*/base::DoNothing())
          .is_ok(),
      InitSucceeds());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(
      wrapper->ProcessTexture(shared_image, /*decode_fence=*/nullptr).is_ok(),
      ProcessTextureSucceeds());
  if (GetProcessorProxyInit() &&
      SUCCEEDED(GetCreateVideoProcessorOutputView())) {
    EXPECT_EQ(processor_raw->last_input_texture_.Get(), input_texture.Get());
    EXPECT_EQ(processor_raw->last_input_array_slice_, kArraySlice);
  }

  if (InitSucceeds()) {
    // Also expect that the input and copy spaces were provided to the video
    // processor as the stream and output color spaces, respectively.
    EXPECT_TRUE(processor_raw->last_stream_color_space_);
    EXPECT_EQ(*processor_raw->last_stream_color_space_,
              gfx::ColorSpaceWin::GetDXGIColorSpace(input_color_space));
    EXPECT_TRUE(processor_raw->last_output_color_space_);
    EXPECT_EQ(*processor_raw->last_output_color_space_,
              gfx::ColorSpaceWin::GetDXGIColorSpace(output_color_space));
  }

  // TODO: verify that these aren't sent multiple times, unless they change.
}

class CopyingTexture2DWrapperColorSpaceTest : public ::testing::Test {
 public:
  enum class DxgiExpectation { kG22TopLeft, kFromColorSpaces };

  void SetUp() override {
    gpu_task_runner_ = task_environment_.GetMainThreadTaskRunner();
  }

  void ExpectVideoProcessorDxgiColorSpaces(
      const gfx::ColorSpace& input_color_space,
      const gfx::ColorSpace& output_color_space,
      DXGI_FORMAT input_format,
      DXGI_FORMAT output_format,
      bool enable_workaround,
      DxgiExpectation expected) {
    SCOPED_TRACE(::testing::Message()
                 << input_color_space.ToString() << " -> "
                 << output_color_space.ToString()
                 << " enable_workaround=" << enable_workaround << " expected="
                 << (expected == DxgiExpectation::kG22TopLeft
                         ? "kG22TopLeft"
                         : "kFromColorSpaces"));
    gpu::GpuDriverBugWorkarounds workarounds;
    workarounds.use_g22_topleft_color_space_for_yuv_vp = enable_workaround;
    auto processor = MakeProcessor();
    MockVideoProcessorProxy* const processor_raw = processor.get();
    auto wrapper = std::make_unique<CopyingTexture2DWrapper>(
        gfx::Size(), input_color_space, output_color_space,
        MakeTextureWrapper(), processor, MakeTexture(output_format),
        workarounds);
    auto input_texture = MakeTexture(input_format);
    auto picture_buffer = CreatePictureBuffer(gpu_task_runner_, input_texture);
    ASSERT_TRUE(wrapper
                    ->Init(gpu_task_runner_,
                           base::BindRepeating(&UselessHelper), input_texture,
                           /*array_slice=*/0, picture_buffer,
                           /*picture_buffer_gpu_resource_init_done_cb=*/
                           base::DoNothing())
                    .is_ok());
    ASSERT_TRUE(processor_raw->last_stream_color_space_);
    ASSERT_TRUE(processor_raw->last_output_color_space_);
    DXGI_COLOR_SPACE_TYPE expected_stream;
    DXGI_COLOR_SPACE_TYPE expected_output;
    switch (expected) {
      case DxgiExpectation::kG22TopLeft:
        expected_stream = expected_output =
            DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_TOPLEFT_P2020;
        break;
      case DxgiExpectation::kFromColorSpaces:
        expected_stream =
            gfx::ColorSpaceWin::GetDXGIColorSpace(input_color_space);
        expected_output =
            gfx::ColorSpaceWin::GetDXGIColorSpace(output_color_space);
        break;
    }
    EXPECT_EQ(*processor_raw->last_stream_color_space_, expected_stream);
    EXPECT_EQ(*processor_raw->last_output_color_space_, expected_output);
  }

 private:
  scoped_refptr<MockVideoProcessorProxy> MakeProcessor() {
    auto processor = base::MakeRefCounted<MockVideoProcessorProxy>();
    ON_CALL(*processor, MockInit(_, _))
        .WillByDefault(Return(D3DStatus::Codes::kOk));
    return processor;
  }

  std::unique_ptr<MockTexture2DWrapper> MakeTextureWrapper() {
    auto wrapper = std::make_unique<MockTexture2DWrapper>();
    ON_CALL(*wrapper, Init(_, _, _, _, _, _))
        .WillByDefault(Return(D3DStatus::Codes::kOk));
    return wrapper;
  }

  ComD3D11Texture2D MakeTexture(DXGI_FORMAT format) {
    auto texture = MakeComPtr<D3D11Texture2DMock>();
    ON_CALL(*texture.Get(), GetDesc(_))
        .WillByDefault([format](D3D11_TEXTURE2D_DESC* desc) {
          *desc = {};
          desc->Format = format;
        });
    return texture;
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner_;
};

TEST_F(CopyingTexture2DWrapperColorSpaceTest,
       SetsVideoProcessorDxgiColorSpaces) {
  using TransferID = gfx::ColorSpace::TransferID;
  using RangeID = gfx::ColorSpace::RangeID;
  auto bt2020_yuv = [](TransferID transfer, RangeID range) {
    return gfx::ColorSpace(gfx::ColorSpace::PrimaryID::BT2020, transfer,
                           gfx::ColorSpace::MatrixID::BT2020_NCL, range);
  };
  const gfx::ColorSpace pq_limited_yuv =
      bt2020_yuv(TransferID::PQ, RangeID::LIMITED);
  const gfx::ColorSpace pq_full_yuv = bt2020_yuv(TransferID::PQ, RangeID::FULL);
  const gfx::ColorSpace bt2020_g22_limited_yuv =
      bt2020_yuv(TransferID::BT709, RangeID::LIMITED);
  const gfx::ColorSpace bt2020_g22_full_yuv =
      bt2020_yuv(TransferID::BT709, RangeID::FULL);
  const gfx::ColorSpace hlg_limited_yuv =
      bt2020_yuv(TransferID::HLG, RangeID::LIMITED);
  const gfx::ColorSpace rec709_yuv = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace hdr10_rgb = gfx::ColorSpace::CreateHDR10();

  // NVIDIA zeros Y416->P010 identity copies tagged PQ (G2084).
  ExpectVideoProcessorDxgiColorSpaces(
      pq_limited_yuv, pq_limited_yuv, DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
      /*enable_workaround=*/true, DxgiExpectation::kG22TopLeft);

  // FULL_G22_LEFT identity copies are also zeroed.
  ExpectVideoProcessorDxgiColorSpaces(bt2020_g22_full_yuv, bt2020_g22_full_yuv,
                                      DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
                                      /*enable_workaround=*/true,
                                      DxgiExpectation::kG22TopLeft);

  // PQ limited and full differ as ColorSpaces but share a DXGI tag.
  ExpectVideoProcessorDxgiColorSpaces(
      pq_limited_yuv, pq_full_yuv, DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
      /*enable_workaround=*/true, DxgiExpectation::kG22TopLeft);

  // With the flag off, PQ identity keeps the G2084 tags.
  ExpectVideoProcessorDxgiColorSpaces(
      pq_limited_yuv, pq_limited_yuv, DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
      /*enable_workaround=*/false, DxgiExpectation::kFromColorSpaces);

  // YUV->RGB is not a YUV copy.
  ExpectVideoProcessorDxgiColorSpaces(
      pq_limited_yuv, hdr10_rgb, DXGI_FORMAT_Y416,
      DXGI_FORMAT_R10G10B10A2_UNORM, /*enable_workaround=*/true,
      DxgiExpectation::kFromColorSpaces);

  // Mismatched DXGI tags are a conversion, not a copy.
  ExpectVideoProcessorDxgiColorSpaces(
      pq_limited_yuv, rec709_yuv, DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
      /*enable_workaround=*/true, DxgiExpectation::kFromColorSpaces);

  // PQ->G22 TOPLEFT is a conversion, not the identity-copy workaround.
  ExpectVideoProcessorDxgiColorSpaces(pq_limited_yuv, bt2020_g22_limited_yuv,
                                      DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
                                      /*enable_workaround=*/true,
                                      DxgiExpectation::kFromColorSpaces);

  // HLG identity already uses a working DXGI tag.
  ExpectVideoProcessorDxgiColorSpaces(
      hlg_limited_yuv, hlg_limited_yuv, DXGI_FORMAT_Y416, DXGI_FORMAT_P010,
      /*enable_workaround=*/true, DxgiExpectation::kFromColorSpaces);

  // Rec709 NV12 is the 8-bit identity path.
  ExpectVideoProcessorDxgiColorSpaces(
      rec709_yuv, rec709_yuv, DXGI_FORMAT_NV12, DXGI_FORMAT_NV12,
      /*enable_workaround=*/true, DxgiExpectation::kFromColorSpaces);
}

class CopyingTexture2DWrapperDecodeFenceTest : public ::testing::Test {
 public:
  const uint64_t kDecodeFenceValue = 5;

  void SetUp() override {
    // Mock out D3D functions.
    device_ = MakeComPtr<NiceMock<D3D11DeviceMock>>();
    device_context_ = MakeComPtr<NiceMock<D3D11DeviceContextMock>>();
    d3d11_fence_ = MakeComPtr<NiceMock<D3D11FenceMock>>();
    input_texture_ = MakeComPtr<NiceMock<D3D11Texture2DMock>>();
    signal_device_ = MakeComPtr<NiceMock<D3D11DeviceMock>>();
    ON_CALL(*signal_device_.Get(), QueryInterface(__uuidof(ID3D11Device5), _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(signal_device_.Get()));
    ON_CALL(*signal_device_.Get(),
            CreateFence(0, D3D11_FENCE_FLAG_SHARED, __uuidof(ID3D11Fence), _))
        .WillByDefault(SetComPointeeAndReturnOk<3>(d3d11_fence_.Get()));
    ON_CALL(*d3d11_fence_.Get(),
            CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, _))
        .WillByDefault(
            [](const SECURITY_ATTRIBUTES*, DWORD, LPCWSTR, HANDLE* handle) {
              *handle = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
              return *handle ? S_OK : HRESULT_FROM_WIN32(::GetLastError());
            });
    ON_CALL(*input_texture_.Get(), GetDevice(_))
        .WillByDefault(SetComPointee<0>(device_.Get()));
    ON_CALL(*device_.Get(), QueryInterface(__uuidof(ID3D11Device5), _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(device_.Get()));
    ON_CALL(*device_.Get(), OpenSharedFence(_, __uuidof(ID3D11Fence), _))
        .WillByDefault(SetComPointeeAndReturnOk<2>(d3d11_fence_.Get()));
    ON_CALL(*device_.Get(), GetImmediateContext(_))
        .WillByDefault(SetComPointee<0>(device_context_.Get()));
    ON_CALL(*device_context_.Get(),
            QueryInterface(__uuidof(ID3D11DeviceContext4), _))
        .WillByDefault(SetComPointeeAndReturnOk<1>(device_context_.Get()));

    // Ensures that wait will be called by returning a completed value less
    // than the decode fence value.
    ON_CALL(*d3d11_fence_.Get(), GetCompletedValue())
        .WillByDefault(Return(kDecodeFenceValue - 1));

    processor_ = base::MakeRefCounted<MockVideoProcessorProxy>();
    ON_CALL(*processor_, MockInit(_, _))
        .WillByDefault(Return(D3DStatus::Codes::kOk));

    auto output_wrapper = std::make_unique<MockTexture2DWrapper>();
    output_wrapper_ = output_wrapper.get();
    ON_CALL(*output_wrapper_, Init(_, _, _, _, _, _))
        .WillByDefault(Return(D3DStatus::Codes::kOk));
    wrapper_ = std::make_unique<CopyingTexture2DWrapper>(
        gfx::Size(), gfx::ColorSpace::CreateREC709(),
        gfx::ColorSpace::CreateREC709(), std::move(output_wrapper), processor_,
        /*output_texture=*/nullptr, gpu::GpuDriverBugWorkarounds());
    auto picture_buffer = CreatePictureBuffer(
        task_environment_.GetMainThreadTaskRunner(), input_texture_);
    ASSERT_TRUE(wrapper_
                    ->Init(task_environment_.GetMainThreadTaskRunner(),
                           CreateMockHelperCB(),
                           ComD3D11Texture2D(input_texture_),
                           /*array_slice=*/0, picture_buffer,
                           /*picture_buffer_gpu_resource_init_done_cb=*/
                           base::DoNothing())
                    .is_ok());
  }

  scoped_refptr<gfx::D3DSharedFence> CreateDecodeFence() {
    scoped_refptr<gfx::D3DSharedFence> fence =
        gfx::D3DSharedFence::CreateForD3D11(signal_device_);
    CHECK(fence);
    fence->Update(kDecodeFenceValue);
    return fence;
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  Microsoft::WRL::ComPtr<NiceMock<D3D11DeviceMock>> signal_device_;
  Microsoft::WRL::ComPtr<NiceMock<D3D11DeviceMock>> device_;
  Microsoft::WRL::ComPtr<NiceMock<D3D11DeviceContextMock>> device_context_;
  Microsoft::WRL::ComPtr<NiceMock<D3D11FenceMock>> d3d11_fence_;
  Microsoft::WRL::ComPtr<NiceMock<D3D11Texture2DMock>> input_texture_;
  scoped_refptr<MockVideoProcessorProxy> processor_;
  std::unique_ptr<CopyingTexture2DWrapper> wrapper_;
  raw_ptr<MockTexture2DWrapper> output_wrapper_ = nullptr;
};

// The video processor reads the decoded texture, so the copy must be ordered
// after the decode fence on the input texture's device.
TEST_F(CopyingTexture2DWrapperDecodeFenceTest, WaitsForDecodeFenceBeforeCopy) {
  {
    // Make sure calls are in order.
    InSequence sequence;
    // Expect the decode fence to be waited on before any processing occurs.
    EXPECT_CALL(
        *device_context_.Get(),
        Wait(static_cast<ID3D11Fence*>(d3d11_fence_.Get()), kDecodeFenceValue))
        .WillOnce(Return(S_OK));

    EXPECT_CALL(*output_wrapper_, MockBeginSharedImageAccess())
        .WillOnce(Return(D3DStatus::Codes::kOk));
    EXPECT_CALL(*processor_, MockVideoProcessorBlt()).WillOnce(Return(S_OK));
    EXPECT_CALL(*output_wrapper_, MockProcessTexture())
        .WillOnce(Return(D3DStatus::Codes::kOk));
  }

  scoped_refptr<gpu::ClientSharedImage> shared_image;
  EXPECT_TRUE(
      wrapper_->ProcessTexture(shared_image, CreateDecodeFence()).is_ok());
}

TEST_F(CopyingTexture2DWrapperDecodeFenceTest,
       DoesNotCopyIfDecodeFenceWaitFails) {
  {
    // Make sure calls are in order.
    InSequence sequence;
    // Expect the decode fence to be waited on before any processing occurs.
    EXPECT_CALL(*device_context_.Get(), Wait(_, kDecodeFenceValue))
        .WillOnce(Return(E_FAIL));
    EXPECT_CALL(*output_wrapper_, MockBeginSharedImageAccess()).Times(0);
    EXPECT_CALL(*processor_, MockVideoProcessorBlt()).Times(0);
    EXPECT_CALL(*output_wrapper_, MockProcessTexture()).Times(0);
  }
  scoped_refptr<gpu::ClientSharedImage> shared_image;
  D3DStatus status =
      wrapper_->ProcessTexture(shared_image, CreateDecodeFence());
  EXPECT_EQ(status.code(), D3DStatus::Codes::kWaitForFenceFailed);
}

}  // namespace media
