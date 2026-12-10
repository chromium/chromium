// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/win/scoped_handle.h"
#include "gpu/command_buffer/service/dawn_context_provider.h"
#include "gpu/command_buffer/service/dxgi_shared_handle_manager.h"
#include "gpu/command_buffer/service/memory_tracking.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/ipc/service/gpu_channel.h"
#include "gpu/ipc/service/gpu_channel_manager.h"
#include "gpu/ipc/service/gpu_channel_test_common.h"
#include "gpu/ipc/service/shared_image_stub.h"
#include "media/base/win/d3d11_mocks.h"
#include "media/base/win/d3d12_mocks.h"
#include "media/base/win/test_utils.h"
#include "media/gpu/test/fake_command_buffer_helper.h"
#include "media/gpu/windows/d3d_picture_buffer.h"
#include "media/gpu/windows/d3d_texture_wrapper.h"
#include "media/gpu/windows/format_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/dawn/include/dawn/dawn_proc.h"
#include "third_party/dawn/include/dawn/native/DawnNative.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gfx/win/d3d_shared_fence.h"
#include "ui/gl/gl_context_egl.h"
#include "ui/gl/gl_egl_api_implementation.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/init/gl_factory.h"
#include "ui/gl/test/gl_surface_test_support.h"

using ::testing::_;
using ::testing::Bool;
using ::testing::Combine;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::Values;

namespace media {

namespace {

class VideoCommandBufferHelper : public CommandBufferHelper {
 public:
  VideoCommandBufferHelper(
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      gpu::GpuChannel* channel)
      : CommandBufferHelper(std::move(task_runner)), channel_(channel) {}

  MOCK_METHOD(void,
              WaitForSyncToken,
              (gpu::SyncToken, base::OnceClosure),
              (override));

  gpu::SharedImageStub* GetSharedImageStub() override {
    return channel_->shared_image_stub();
  }

  gpu::SharedImageManager* GetSharedImageManager() override {
    return channel_->gpu_channel_manager()->shared_image_manager();
  }

  gpu::MemoryTypeTracker* GetMemoryTypeTracker() override {
    return &memory_type_tracker_;
  }

 private:
  ~VideoCommandBufferHelper() override = default;

  const raw_ptr<gpu::GpuChannel> channel_;
  gpu::MemoryTypeTracker memory_type_tracker_{nullptr};
};

}  // namespace

class D3DTextureWrapperTest : public gpu::GpuChannelTestCommon {
 public:
  D3DTextureWrapperTest() : GpuChannelTestCommon(/*use_stub_bindings=*/false) {}

  void SetUp() override {
    auto* channel = CreateChannel(/*client_id=*/1, /*is_gpu_host=*/false);
    ASSERT_TRUE(channel);
    ASSERT_TRUE(channel->shared_image_stub());
    helper_ = base::MakeRefCounted<VideoCommandBufferHelper>(
        task_environment().GetMainThreadTaskRunner(), channel);
  }

  void TearDown() override {
    if (helper_) {
      ASSERT_TRUE(base::test::RunUntil([&] { return helper_->HasOneRef(); }));
      helper_.reset();
    }
  }

 protected:
  GetCommandBufferHelperCB GetHelperCallback() {
    return base::BindRepeating(
        [](scoped_refptr<VideoCommandBufferHelper> helper)
            -> CommandBufferHelperPtr { return helper; },
        helper_);
  }

  scoped_refptr<VideoCommandBufferHelper> helper_;
};

TEST_F(D3DTextureWrapperTest, InitWithD3D11Texture) {
  auto task_runner = task_environment().GetMainThreadTaskRunner();
  auto texture = MakeComPtr<NiceMock<D3D11Texture2DMock>>();
  auto device = MakeComPtr<NiceMock<D3D11DeviceMock>>();
  auto multithread = MakeComPtr<NiceMock<D3D11MultithreadMock>>();
  ON_CALL(*device.Get(), QueryInterface(_, _))
      .WillByDefault(Return(E_NOINTERFACE));
  EXPECT_CALL(*device.Get(), QueryInterface(__uuidof(ID3D11Multithread), _))
      .WillOnce(SetComPointeeAndReturnOk<1>(multithread.Get()));
  ON_CALL(*multithread.Get(), GetMultithreadProtected())
      .WillByDefault(Return(FALSE));
  EXPECT_CALL(*texture.Get(), GetDevice(_))
      .WillOnce(SetComPointee<0>(device.Get()));
  EXPECT_CALL(*texture.Get(), GetDesc(_))
      .Times(2)
      .WillRepeatedly([](D3D11_TEXTURE2D_DESC* desc) {
        *desc = {};
        desc->Width = 100;
        desc->Height = 200;
        desc->ArraySize = 4;
        desc->Format = DXGI_FORMAT_NV12;
      });
  const gfx::Size size(100, 200);
  DefaultD3DTextureWrapper wrapper(
      size, gfx::ColorSpace(), viz::MultiPlaneFormat::kNV12,
      ComD3D11Device(device), gpu::GpuDriverBugWorkarounds());
  base::RunLoop run_loop;
  base::MockCallback<D3DTextureWrapper::PictureBufferGPUResourceInitDoneCB>
      init_done_cb;
  EXPECT_CALL(init_done_cb, Run(_)).WillOnce([&] { run_loop.Quit(); });
  EXPECT_EQ(wrapper
                .Init(task_runner, GetHelperCallback(),
                      ComD3D11Texture2D(texture), /*array_slice=*/3,
                      /*picture_buffer=*/nullptr, init_done_cb.Get())
                .code(),
            D3DStatus::Codes::kOk);
  run_loop.Run();

  scoped_refptr<gpu::ClientSharedImage> shared_image;
  ASSERT_TRUE(
      wrapper.ProcessTexture(shared_image, /*decode_fence=*/nullptr).is_ok());
  ASSERT_TRUE(shared_image);
  EXPECT_EQ(shared_image->size(), size);
  EXPECT_TRUE(shared_image->usage().Has(gpu::SHARED_IMAGE_USAGE_SCANOUT));
  auto representation = helper_->GetSharedImageManager()->ProduceVideo(
      ComD3D11Device(device), shared_image->mailbox(),
      helper_->GetMemoryTypeTracker());
  ASSERT_TRUE(representation);
  auto access = representation->BeginScopedWriteAccess();
  ASSERT_TRUE(access);
  EXPECT_EQ(access->GetD3D11Texture().texture.Get(), texture.Get());
  EXPECT_EQ(access->GetD3D11Texture().array_index, 3u);
}

class D3D12TextureWrapperTest : public D3DTextureWrapperTest {
 public:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(D3DTextureWrapperTest::SetUp());

    dawnProcSetProcs(&dawn::native::GetProcs());
    features::InitSkiaGraphiteDefaultParamsForTesting();
    dawn_context_provider_ = gpu::DawnContextProvider::CreateWithBackend(
        wgpu::BackendType::D3D12, /*force_fallback_adapter=*/false,
        gpu::GpuPreferences(), gpu::GpuFeatureInfo());
    ASSERT_TRUE(dawn_context_provider_);

    auto& context_state = helper_->GetSharedImageStub()->shared_context_state();
    original_context_state_ = context_state;
    auto graphite_context_state = base::MakeRefCounted<gpu::SharedContextState>(
        context_state->context(), /*use_virtualized_gl_contexts=*/false,
        base::DoNothing(), gpu::GrContextType::kGraphiteDawn,
        /*vulkan_context_provider=*/nullptr, dawn_context_provider_.get());
    ASSERT_TRUE(graphite_context_state->InitializeGL(
        gpu::GpuPreferences(), gpu::GpuDriverBugWorkarounds(),
        gpu::GpuFeatureInfo()));
    ASSERT_TRUE(graphite_context_state->InitializeSkia(
        gpu::GpuPreferences(), gpu::GpuDriverBugWorkarounds()));
    context_state = std::move(graphite_context_state);
  }

  void TearDown() override {
    D3DTextureWrapperTest::TearDown();
    channel_manager()->DestroyAllChannels();
    if (original_context_state_) {
      ASSERT_TRUE(
          original_context_state_->MakeCurrent(nullptr, /*needs_gl=*/true));
      original_context_state_.reset();
    }
    dawn_context_provider_.reset();
    dawnProcSetProcs(nullptr);
  }

 private:
  std::unique_ptr<gpu::DawnContextProvider> dawn_context_provider_;
  scoped_refptr<gpu::SharedContextState> original_context_state_;
};

TEST_F(D3D12TextureWrapperTest, InitRejectsUnsupportedD3D12Format) {
  auto task_runner = task_environment().GetMainThreadTaskRunner();
  ComD3D12Resource resource = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  ComD3D12CommandQueue command_queue =
      MakeComPtr<NiceMock<D3D12CommandQueueMock>>();
  DefaultD3DTextureWrapper wrapper(
      gfx::Size(), gfx::ColorSpace(), viz::SinglePlaneFormat::kRGBA_4444,
      command_queue, gpu::GpuDriverBugWorkarounds());
  base::MockCallback<GetCommandBufferHelperCB> get_helper_cb;
  EXPECT_CALL(get_helper_cb, Run()).Times(0);

  EXPECT_EQ(wrapper
                .Init(task_runner, get_helper_cb.Get(), std::move(resource),
                      /*array_slice=*/0, /*picture_buffer=*/nullptr,
                      base::DoNothing())
                .code(),
            D3DStatus::Codes::kUnsupportedTextureFormatForBind);
}

TEST_F(D3D12TextureWrapperTest, InitWithD3D12Resource) {
  auto task_runner = task_environment().GetMainThreadTaskRunner();
  auto resource = MakeComPtr<NiceMock<D3D12ResourceMock>>();
  auto d3d12_device = MakeComPtr<NiceMock<D3D12DeviceMock>>();
  D3D12_RESOURCE_DESC desc = {};
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
  EXPECT_CALL(*resource.Get(), GetDesc()).WillOnce(Return(desc));
  EXPECT_CALL(*resource.Get(), GetDevice(_, _))
      .WillOnce(SetComPointeeAndReturnOk<1>(d3d12_device.Get()));
  auto command_queue = MakeComPtr<NiceMock<D3D12CommandQueueMock>>();
  EXPECT_CALL(*command_queue.Get(), GetDevice(_, _))
      .WillRepeatedly(SetComPointeeAndReturnOk<1>(d3d12_device.Get()));
  const gfx::Size size(100, 200);
  DefaultD3DTextureWrapper wrapper(size, gfx::ColorSpace(),
                                   viz::MultiPlaneFormat::kNV12, command_queue,
                                   gpu::GpuDriverBugWorkarounds());
  base::RunLoop run_loop;
  base::MockCallback<D3DTextureWrapper::PictureBufferGPUResourceInitDoneCB>
      init_done_cb;
  EXPECT_CALL(init_done_cb, Run(_)).WillOnce([&] { run_loop.Quit(); });
  EXPECT_EQ(wrapper
                .Init(task_runner, GetHelperCallback(),
                      ComD3D12Resource(resource), /*array_slice=*/0,
                      /*picture_buffer=*/nullptr, init_done_cb.Get())
                .code(),
            D3DStatus::Codes::kOk);
  run_loop.Run();

  // Use an event as a dummy shared handle for the mocked fence.
  base::win::ScopedHandle fence_handle(
      ::CreateEvent(nullptr, FALSE, FALSE, nullptr));
  ASSERT_TRUE(fence_handle.is_valid());
  auto decode_fence = gfx::D3DSharedFence::CreateFromScopedHandle(
      std::move(fence_handle), gfx::DXGIHandleToken());
  constexpr uint64_t kFenceValue = 7;
  decode_fence->Update(kFenceValue);

  ASSERT_TRUE(wrapper.BeginSharedImageAccess().is_ok());
  scoped_refptr<gpu::ClientSharedImage> shared_image;
  ASSERT_TRUE(wrapper.ProcessTexture(shared_image, decode_fence).is_ok());
  ASSERT_TRUE(shared_image);
  EXPECT_EQ(shared_image->size(), size);
  EXPECT_TRUE(shared_image->usage().Has(gpu::SHARED_IMAGE_USAGE_WEBGPU_READ));
  EXPECT_FALSE(shared_image->usage().Has(gpu::SHARED_IMAGE_USAGE_SCANOUT));
  EXPECT_EQ(helper_->GetSharedImageManager()
                ->dxgi_shared_handle_manager()
                ->GetSharedHandleMapSizeForTesting(),
            0u);

  auto fence = MakeComPtr<NiceMock<D3D12FenceMock>>();
  EXPECT_CALL(*d3d12_device.Get(),
              OpenSharedHandle(decode_fence->GetSharedHandle(),
                               __uuidof(ID3D12Fence), _))
      .WillOnce(SetComPointeeAndReturnOk<2>(fence.Get()));
  EXPECT_CALL(*fence.Get(), GetCompletedValue()).WillOnce(Return(0));
  EXPECT_CALL(*command_queue.Get(), Wait(fence.Get(), kFenceValue))
      .WillOnce(Return(S_OK));
  auto representation = helper_->GetSharedImageManager()->ProduceVideo(
      command_queue, shared_image->mailbox(), helper_->GetMemoryTypeTracker());
  ASSERT_TRUE(representation);
  auto read_access = representation->BeginScopedReadAccess();
  ASSERT_TRUE(read_access);
}

class D3D11TextureWrapperUnittest : public ::testing::Test {
 public:
  void SetUp() override {
    task_runner_ = task_environment_.GetMainThreadTaskRunner();

    display_ = gl::GLSurfaceTestSupport::InitializeOneOffImplementation(
        gl::GLImplementationParts(gl::ANGLEImplementation::kD3D11));
    surface_ = gl::init::CreateOffscreenGLSurface(display_, gfx::Size());
    share_group_ = new gl::GLShareGroup();
    context_ = gl::init::CreateGLContext(share_group_.get(), surface_.get(),
                                         gl::GLContextAttribs());
    context_->MakeCurrent(surface_.get());

    // Create some objects that most tests want.
    fake_command_buffer_helper_ =
        base::MakeRefCounted<FakeCommandBufferHelper>(task_runner_);
    get_helper_cb_ = base::BindRepeating(
        [](scoped_refptr<CommandBufferHelper> helper) { return helper; },
        fake_command_buffer_helper_);
  }

  void TearDown() override {
    context_->ReleaseCurrent(surface_.get());
    context_ = nullptr;
    share_group_ = nullptr;
    surface_ = nullptr;
    gl::GLSurfaceTestSupport::ShutdownGL(display_);
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  scoped_refptr<gl::GLSurface> surface_;
  scoped_refptr<gl::GLShareGroup> share_group_;
  scoped_refptr<gl::GLContext> context_;

  // Made-up size for the images.
  const gfx::Size size_{100, 200};
  // Made-up color space for the images.
  const gfx::ColorSpace color_space_ = gfx::ColorSpace::CreateSRGB();

  // CommandBufferHelper, and a callback that returns it.  Useful to initialize
  // a wrapper.
  scoped_refptr<FakeCommandBufferHelper> fake_command_buffer_helper_;
  GetCommandBufferHelperCB get_helper_cb_;

  raw_ptr<gl::GLDisplay> display_ = nullptr;

  ComD3D11Texture2D CreateTexture() {
    return MakeComPtr<NiceMock<D3D11Texture2DMock>>();
  }
};

TEST_F(D3D11TextureWrapperUnittest, NV12InitSucceeds) {
  auto wrapper = std::make_unique<DefaultD3DTextureWrapper>(
      size_, color_space_, viz::MultiPlaneFormat::kNV12, ComD3D11Device(),
      gpu::GpuDriverBugWorkarounds());
  const D3DStatus init_result = wrapper->Init(
      task_runner_, get_helper_cb_, CreateTexture(), /*array_slice=*/0,
      /*picture_buffer=*/nullptr,
      /*picture_buffer_gpu_resource_init_done_cb=*/base::DoNothing());
  EXPECT_EQ(init_result.code(), D3DStatus::Codes::kOk);

  // TODO: verify that ProcessTexture processes both textures.
}

TEST_F(D3D11TextureWrapperUnittest, BGRA8InitSucceeds) {
  auto wrapper = std::make_unique<DefaultD3DTextureWrapper>(
      size_, color_space_, viz::SinglePlaneFormat::kBGRA_8888, ComD3D11Device(),
      gpu::GpuDriverBugWorkarounds());
  const D3DStatus init_result = wrapper->Init(
      task_runner_, get_helper_cb_, CreateTexture(), /*array_slice=*/0,
      /*picture_buffer=*/nullptr,
      /*picture_buffer_gpu_resource_init_done_cb=*/base::DoNothing());
  EXPECT_EQ(init_result.code(), D3DStatus::Codes::kOk);
}

TEST_F(D3D11TextureWrapperUnittest, RGBA102InitSucceeds) {
  auto wrapper = std::make_unique<DefaultD3DTextureWrapper>(
      size_, color_space_, viz::SinglePlaneFormat::kRGBA_1010102,
      ComD3D11Device(), gpu::GpuDriverBugWorkarounds());
  const D3DStatus init_result = wrapper->Init(
      task_runner_, get_helper_cb_, CreateTexture(), /*array_slice=*/0,
      /*picture_buffer=*/nullptr,
      /*picture_buffer_gpu_resource_init_done_cb=*/base::DoNothing());
  EXPECT_EQ(init_result.code(), D3DStatus::Codes::kOk);
}

TEST_F(D3D11TextureWrapperUnittest, P010InitSucceeds) {
  auto wrapper = std::make_unique<DefaultD3DTextureWrapper>(
      size_, color_space_, viz::MultiPlaneFormat::kP010, ComD3D11Device(),
      gpu::GpuDriverBugWorkarounds());
  const D3DStatus init_result = wrapper->Init(
      task_runner_, get_helper_cb_, CreateTexture(), /*array_slice=*/0,
      /*picture_buffer=*/nullptr,
      /*picture_buffer_gpu_resource_init_done_cb=*/base::DoNothing());
  EXPECT_EQ(init_result.code(), D3DStatus::Codes::kOk);
}

TEST_F(D3D11TextureWrapperUnittest, UnknownInitFails) {
  auto wrapper = std::make_unique<DefaultD3DTextureWrapper>(
      size_, color_space_, viz::SinglePlaneFormat::kRGBA_4444, ComD3D11Device(),
      gpu::GpuDriverBugWorkarounds());
  const D3DStatus init_result = wrapper->Init(
      task_runner_, get_helper_cb_, CreateTexture(), /*array_slice=*/0,
      /*picture_buffer=*/nullptr,
      /*picture_buffer_gpu_resource_init_done_cb=*/base::DoNothing());
  EXPECT_NE(init_result.code(), D3DStatus::Codes::kOk);
}

}  // namespace media
