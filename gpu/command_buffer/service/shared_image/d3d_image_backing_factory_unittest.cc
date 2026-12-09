// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/d3d_image_backing_factory.h"

#include <dawn/dawn_proc.h>
#include <dawn/native/D3D12Backend.h>
#include <dawn/native/DawnNative.h>
#include <dawn/webgpu_cpp.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#include "base/bits.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/win/scoped_handle.h"
#include "cc/test/pixel_comparator.h"
#include "cc/test/pixel_test_utils.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/dawn_context_provider.h"
#include "gpu/command_buffer/service/dxgi_shared_handle_manager.h"
#include "gpu/command_buffer/service/graphite_utils.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/compound_image_backing.h"
#include "gpu/command_buffer/service/shared_image/cpu_readback_upload_copy_strategy.h"
#include "gpu/command_buffer/service/shared_image/d3d_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_copy_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "third_party/skia/include/gpu/ganesh/SkImageGanesh.h"
#include "third_party/skia/include/gpu/ganesh/SkSurfaceGanesh.h"
#include "third_party/skia/include/gpu/graphite/Surface.h"
#include "third_party/skia/include/private/chromium/GrPromiseImageTexture.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gfx/win/d3d_shared_fence.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/dc_surface_solid_color_pool.h"
#include "ui/gl/direct_composition_support.h"
#include "ui/gl/gl_angle_util_win.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_factory.h"

#define SCOPED_GL_CLEANUP_VAR(api, func, var)            \
  base::ScopedClosureRunner delete_##var(base::BindOnce( \
      [](gl::GLApi* api, GLuint var) { api->gl##func##Fn(var); }, api, var))

#define SCOPED_GL_CLEANUP_PTR(api, func, n, var)                           \
  base::ScopedClosureRunner delete_##var(base::BindOnce(                   \
      [](gl::GLApi* api, GLuint var) { api->gl##func##Fn(n, &var); }, api, \
      var))

namespace gpu {
namespace {

static const char* kVertexShaderSrc =
    "attribute vec2 a_position;\n"
    "varying vec2 v_texCoord;\n"
    "void main() {\n"
    "  gl_Position = vec4(a_position.x, a_position.y, 0.0, 1.0);\n"
    "  v_texCoord = (a_position + vec2(1.0, 1.0)) * 0.5;\n"
    "}\n";

void FillNV12(uint8_t* data,
              const gfx::Size& size,
              uint8_t y_fill_value,
              uint8_t u_fill_value,
              uint8_t v_fill_value) {
  const size_t kYPlaneSize = size.width() * size.height();
  UNSAFE_TODO(memset(data, y_fill_value, kYPlaneSize));
  uint8_t* uv_data = UNSAFE_TODO(data + kYPlaneSize);
  const size_t kUVPlaneSize = kYPlaneSize / 2;
  for (size_t i = 0; i < kUVPlaneSize; i += 2) {
    UNSAFE_TODO(uv_data[i]) = u_fill_value;
    UNSAFE_TODO(uv_data[i + 1]) = v_fill_value;
  }
}

void CheckNV12(const uint8_t* data,
               size_t stride,
               const gfx::Size& size,
               uint8_t y_fill_value,
               uint8_t u_fill_value,
               uint8_t v_fill_value) {
  const size_t kYPlaneSize = stride * size.height();
  const uint8_t* uv_data = UNSAFE_TODO(data + kYPlaneSize);
  for (int i = 0; i < size.height(); i++) {
    for (int j = 0; j < size.width(); j++) {
      // ASSERT instead of EXPECT to exit on first failure to avoid log spam.
      ASSERT_EQ(UNSAFE_TODO(*(data + i * stride + j)), y_fill_value);
      if (i < size.height() / 2) {
        const uint8_t uv_value = (j % 2 == 0) ? u_fill_value : v_fill_value;
        ASSERT_EQ(UNSAFE_TODO(*(uv_data + i * stride + j)), uv_value);
      }
    }
  }
}

HRESULT CreateD3D12Texture(ID3D12Device* device,
                           const gfx::Size& size,
                           D3D12_HEAP_FLAGS heap_flags,
                           ID3D12Resource** resource) {
  D3D12_HEAP_PROPERTIES heap_properties = {.Type = D3D12_HEAP_TYPE_DEFAULT};
  D3D12_RESOURCE_DESC resource_desc = {
      .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
      .Width = static_cast<UINT64>(size.width()),
      .Height = static_cast<UINT>(size.height()),
      .DepthOrArraySize = 1,
      .MipLevels = 1,
      .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
      .SampleDesc = {.Count = 1},
      // The render-target capability is needed for D3D11 import.
      .Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS |
               D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
  };
  return device->CreateCommittedResource(
      &heap_properties, heap_flags, &resource_desc, D3D12_RESOURCE_STATE_COMMON,
      nullptr, IID_PPV_ARGS(resource));
}

}  // anonymous namespace

class D3DImageBackingFactoryTestBase : public testing::Test {
 public:
  void SetUp() override {
    surface_ = gl::init::CreateOffscreenGLSurface(gl::GetDefaultDisplayEGL(),
                                                  gfx::Size());
    ASSERT_TRUE(surface_);
    context_ = gl::init::CreateGLContext(nullptr, surface_.get(),
                                         gl::GLContextAttribs());
    ASSERT_TRUE(context_);
    bool result = context_->MakeCurrent(surface_.get());
    ASSERT_TRUE(result);

    memory_type_tracker_ = std::make_unique<MemoryTypeTracker>(nullptr);
    shared_image_representation_factory_ =
        std::make_unique<SharedImageRepresentationFactory>(
            &shared_image_manager_, nullptr);
    dawnProcSetProcs(&dawn::native::GetProcs());
  }

  void TearDown() override { dawnProcSetProcs(nullptr); }

 protected:
  scoped_refptr<gl::GLSurface> surface_;
  scoped_refptr<gl::GLContext> context_;
  SharedImageManager shared_image_manager_;
  std::unique_ptr<MemoryTypeTracker> memory_type_tracker_;
  std::unique_ptr<SharedImageRepresentationFactory>
      shared_image_representation_factory_;
};

class D3DImageBackingFactoryTest
    : public D3DImageBackingFactoryTestBase,
      public testing::WithParamInterface<
          std::pair<GrContextType, SkiaBackendType>> {
 public:
  void SetUp() override {
    D3DImageBackingFactoryTestBase::SetUp();
    GpuDriverBugWorkarounds workarounds;

    auto [gr_context_type, skia_backend_type] = GetParam();
    if (gr_context_type == GrContextType::kGraphiteDawn) {
      if (skia_backend_type == SkiaBackendType::kGraphiteDawnD3D12) {
        feature_list_.InitWithFeatures({features::kDCompOnD3D12}, {});
        // Read by DawnContextProvider::GetDefaultBackendType(). The command
        // line is restored between tests, so this doesn't affect other params.
        base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
            switches::kSkiaGraphiteDawnBackend,
            switches::kSkiaGraphiteDawnBackendD3D12);
      }
      features::InitSkiaGraphiteDefaultParamsForTesting();
      dawn_context_provider_ =
          DawnContextProvider::Create(GpuPreferences(), GpuFeatureInfo());
    }

    context_state_ = base::MakeRefCounted<SharedContextState>(
        context_,
        /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
        gr_context_type, /*vulkan_context_provider=*/nullptr,
        dawn_context_provider_.get());

    auto d3d11_device = context_state_->GetD3D11Device();
    auto d3d12_command_queue = context_state_->GetD3D12CommandQueue();
    ASSERT_TRUE(d3d11_device);

    gl::TryInitializeDirectComposition(
        d3d11_device, d3d12_command_queue,
        gl::CreateDCSurfaceSolidColorPoolFactory(d3d11_device));
    if (context_state_->IsGraphiteDawnD3D12()) {
      if (!gl::DirectCompositionTextureSupported() ||
          !gl::GetDirectCompositionD3D12CommandQueue()) {
        GTEST_SKIP() << "IDCompositionTexture backed by a D3D12 resource is "
                        "not supported on this machine";
      }
    }

    shared_image_factory_ = std::make_unique<D3DImageBackingFactory>(
        d3d11_device, shared_image_manager_.dxgi_shared_handle_manager(),
        GLFormatCaps());
    context_state_->InitializeSkia(GpuPreferences(), workarounds);
    context_state_->InitializeGL(GpuPreferences(), workarounds,
                                 GpuFeatureInfo());
    copy_manager_ = base::MakeRefCounted<SharedImageCopyManager>();
    copy_manager_->AddStrategy(
        std::make_unique<CPUReadbackUploadCopyStrategy>());
  }

  void TearDown() override {
    // Need to tear down dawn_context_provider_ before base class reset dawn's
    // proc table.
    context_state_ = nullptr;
    dawn_context_provider_ = nullptr;
    gl::ShutdownDirectComposition();

    D3DImageBackingFactoryTestBase::TearDown();
  }

 protected:
  gpu::SharedImageUsageSet GetDisplayReadUsage() const {
    // SCANOUT is needed for D3D12 to trigger DComp texture path which creates a
    // shared handle required for cross-device (D3D11->D3D12) resource sharing.
    return SHARED_IMAGE_USAGE_DISPLAY_READ |
           (context_state_->IsGraphiteDawnD3D12() ? SHARED_IMAGE_USAGE_SCANOUT
                                                  : SharedImageUsageSet());
  }

  bool ReadPixels(SkiaImageRepresentation::ScopedReadAccess* scoped_access,
                  const sk_sp<SkImage>& sk_image,
                  const SkImageInfo& dst_info,
                  void* dst_pointer,
                  size_t dst_bytes_per_row,
                  int src_x,
                  int src_y) const {
    if (context_state_->gr_context()) {
      return sk_image->readPixels(context_state_->gr_context(), dst_info,
                                  dst_pointer, dst_bytes_per_row, src_x, src_y);
    }
    DCHECK(context_state_->graphite_shared_context());
    DCHECK(context_state_->gpu_main_graphite_recorder());
    return GraphiteReadPixelsSync(context_state_->graphite_shared_context(),
                                  context_state_->gpu_main_graphite_recorder(),
                                  scoped_access, sk_image.get(), dst_info,
                                  dst_pointer, dst_bytes_per_row, 0, 0);
  }

  void CheckSkiaPixels(
      SkiaImageRepresentation::ScopedReadAccess* scoped_read_access,
      const gfx::Size& size,
      const std::vector<uint8_t>& expected_color) const {
    auto sk_image =
          scoped_read_access->CreateSkImage(context_state_.get());

    EXPECT_EQ(size.width(), sk_image->width());
    EXPECT_EQ(size.height(), sk_image->height());

    const SkImageInfo dst_info =
        SkImageInfo::Make(size.width(), size.height(), kRGBA_8888_SkColorType,
                          kOpaque_SkAlphaType, nullptr);

    const size_t num_pixels = static_cast<size_t>(size.width()) * size.height();
    std::vector<uint8_t> dst_pixels(num_pixels * 4);

    // Read back pixels from Sk Image.
    EXPECT_TRUE(ReadPixels(scoped_read_access, sk_image, dst_info,
                           dst_pixels.data(), dst_info.minRowBytes(), 0, 0));

    auto dst_pixels_span = base::span(dst_pixels);
    for (size_t i = 0; i < num_pixels; i++) {
      // Compare the pixel values.
      auto pixel = dst_pixels_span.subspan(i * 4u, 4u);
      EXPECT_EQ(pixel[0], expected_color[0]);
      EXPECT_EQ(pixel[1], expected_color[1]);
      EXPECT_EQ(pixel[2], expected_color[2]);
      EXPECT_EQ(pixel[3], expected_color[3]);
    }
  }

  void CheckSkiaPixels(const Mailbox& mailbox,
                       const gfx::Size& size,
                       const std::vector<uint8_t>& expected_color) const {
    auto skia_representation =
        shared_image_representation_factory_->ProduceSkia(mailbox,
                                                          context_state_);
    ASSERT_NE(skia_representation, nullptr);

    std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
        scoped_read_access =
            skia_representation->BeginScopedReadAccess(nullptr, nullptr);
    EXPECT_TRUE(scoped_read_access);

    CheckSkiaPixels(scoped_read_access.get(), size, expected_color);
  }

  std::unique_ptr<SharedImageRepresentationFactoryRef> CreateSharedImage(
      gpu::SharedImageUsageSet usage,
      const gfx::Size& size = gfx::Size(1, 1),
      viz::SharedImageFormat format = viz::SinglePlaneFormat::kRGBA_8888,
      const gfx::ColorSpace& color_space = gfx::ColorSpace::CreateSRGB()) {
    auto backing = shared_image_factory_->CreateSharedImage(
        Mailbox::Generate(),
        {format, size, color_space, kTopLeft_GrSurfaceOrigin,
         kPremul_SkAlphaType, usage, "TestLabel"},
        gpu::kNullSurfaceHandle, /*is_thread_safe=*/false);
    if (!backing) {
      return nullptr;
    }
    return shared_image_manager_.Register(std::move(backing),
                                          memory_type_tracker_.get());
  }

  wgpu::Device CreateDawnD3D12Device() {
    static constexpr auto kTimedWaitAny =
        wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor instance_desc = {
        .requiredFeatureCount = 1,
        .requiredFeatures = &kTimedWaitAny,
    };
    dawn::native::Instance instance(&instance_desc);

    wgpu::RequestAdapterOptions adapter_options;
    adapter_options.backendType = wgpu::BackendType::D3D12;
    std::vector<dawn::native::Adapter> adapters =
        instance.EnumerateAdapters(&adapter_options);
    if (adapters.empty()) {
      return nullptr;
    }

    wgpu::DeviceDescriptor device_descriptor;
    device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
    device_descriptor.requiredFeatures = kRequiredFeatures;
    return wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));
  }

  void CheckDawnPixels(
      DawnImageRepresentation::ScopedAccess* scoped_read_access,
      const wgpu::Instance& instance,
      const wgpu::Device& device,
      const gfx::Size& size,
      const std::vector<uint8_t>& expected_color) const;

  // Helper for opening multiple Dawn and Skia scoped access on given mailbox,
  // and checking for the expected color using both APIs concurrently.
  void DawnConcurrentReadTestHelper(const Mailbox& mailbox,
                                    const wgpu::Instance& instance,
                                    const wgpu::Device& device,
                                    const gfx::Size& size,
                                    const std::vector<uint8_t>& expected_color);

  std::unique_ptr<SharedImageRepresentationFactoryRef> CreateVideoImage(
      const gfx::Size& size,
      uint8_t y_fill_value,
      uint8_t u_fill_value,
      uint8_t v_fill_value,
      bool use_shared_handle,
      bool use_factory);
  void RunVideoTest(bool use_shared_handle, bool use_factory);
  void RunOverlayTest(bool use_shared_handle, bool use_factory);
  void RunVideoEndAccessFenceTest(bool use_compound_backing);
  void RunCreateSharedImageFromHandleTest(DXGI_FORMAT dxgi_format);
  void RunCreateFromSharedMemoryMultiplanarTest(bool use_async_copy);
  void RunMultiplanarUploadAndReadback();
  void RunPackedYuvNotImportedToDawnTest(viz::SharedImageFormat format);

  static constexpr wgpu::FeatureName kRequiredFeatures[] = {
      // We need to request internal usage to be able to do operations with
      // internal methods that would need specific usages.
      wgpu::FeatureName::DawnInternalUsages,

      // Required for Dawn interop.
      wgpu::FeatureName::SharedTextureMemoryDXGISharedHandle,
      wgpu::FeatureName::SharedFenceDXGISharedHandle,
  };

  std::unique_ptr<D3DImageBackingFactory> shared_image_factory_;
  std::unique_ptr<DawnContextProvider> dawn_context_provider_;
  scoped_refptr<SharedContextState> context_state_;
  scoped_refptr<SharedImageCopyManager> copy_manager_;
  base::test::ScopedFeatureList feature_list_;
};

// Exercises native D3D12 backing imports without a Graphite context.
class NativeD3D12ImageBackingTest : public D3DImageBackingFactoryTestBase {};

// Verify that the first GL representation lazily exports a handle for
// ANGLE's D3D11 device and subsequent ones reuse it.
TEST_F(NativeD3D12ImageBackingTest, ExportsHandleOnlyForGL) {
  // Create the D3D12 resource on ANGLE's adapter for D3D11 interop.
  auto angle_device = gl::QueryD3D11DeviceObjectFromANGLE();
  ASSERT_TRUE(angle_device);
  Microsoft::WRL::ComPtr<IDXGIDevice> angle_dxgi_device;
  ASSERT_EQ(angle_device.As(&angle_dxgi_device), S_OK);
  Microsoft::WRL::ComPtr<IDXGIAdapter> angle_adapter;
  ASSERT_EQ(angle_dxgi_device->GetAdapter(&angle_adapter), S_OK);
  Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device;
  ASSERT_HRESULT_SUCCEEDED(D3D12CreateDevice(angle_adapter.Get(),
                                             D3D_FEATURE_LEVEL_11_0,
                                             IID_PPV_ARGS(&d3d12_device)));

  Microsoft::WRL::ComPtr<ID3D12Resource> resource;
  ASSERT_HRESULT_SUCCEEDED(CreateD3D12Texture(
      d3d12_device.Get(), gfx::Size(4, 4), D3D12_HEAP_FLAG_SHARED, &resource));
  const Mailbox mailbox = Mailbox::Generate();
  auto backing = D3DImageBacking::CreateFromD3D12Texture(
      mailbox,
      SharedImageInfo(
          viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(4, 4),
          gfx::ColorSpace(),
          SHARED_IMAGE_USAGE_VIDEO_DECODE | SHARED_IMAGE_USAGE_GLES2_READ,
          "NativeD3D12Texture"),
      resource, GLFormatCaps(), GL_TEXTURE_EXTERNAL_OES,
      /*array_slice=*/0);
  ASSERT_TRUE(backing);
  D3DImageBacking* backing_ptr = backing.get();
  backing->SetCleared();
  auto factory_ref = shared_image_manager_.Register(std::move(backing),
                                                    memory_type_tracker_.get());
  EXPECT_FALSE(backing_ptr->angle_d3d11_texture_from_d3d12_for_testing());

  // Producing a video representation must not open an ANGLE texture.
  D3D12_COMMAND_QUEUE_DESC queue_desc = {};
  queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
  ASSERT_EQ(d3d12_device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)),
            S_OK);
  auto video = shared_image_manager_.ProduceVideo(queue, mailbox,
                                                  memory_type_tracker_.get());
  ASSERT_TRUE(video);
  EXPECT_FALSE(backing_ptr->angle_d3d11_texture_from_d3d12_for_testing());

  // The first GL representation opens the ANGLE texture.
  auto gl = shared_image_representation_factory_->ProduceGLTexturePassthrough(
      mailbox);
  ASSERT_TRUE(gl);
  auto opened_d3d11_texture =
      backing_ptr->angle_d3d11_texture_from_d3d12_for_testing();
  EXPECT_TRUE(opened_d3d11_texture);

  // Subsequent GL representations reuse the cached ANGLE texture.
  auto second_gl =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  ASSERT_TRUE(second_gl);
  EXPECT_EQ(backing_ptr->angle_d3d11_texture_from_d3d12_for_testing(),
            opened_d3d11_texture);
}

// Verify GL import fails cleanly for a non-shareable D3D12 resource.
TEST_F(NativeD3D12ImageBackingTest, GLHandleExportFailureReturnsNull) {
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  ASSERT_HRESULT_SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0,
                                             IID_PPV_ARGS(&device)));
  Microsoft::WRL::ComPtr<ID3D12Resource> resource;
  // Omitting D3D12_HEAP_FLAG_SHARED makes shared-handle export fail.
  ASSERT_HRESULT_SUCCEEDED(CreateD3D12Texture(device.Get(), gfx::Size(4, 4),
                                              D3D12_HEAP_FLAG_NONE, &resource));
  const Mailbox mailbox = Mailbox::Generate();
  auto backing = D3DImageBacking::CreateFromD3D12Texture(
      mailbox,
      SharedImageInfo(viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(4, 4),
                      gfx::ColorSpace(), SHARED_IMAGE_USAGE_GLES2_READ,
                      "UnshareableD3D12Texture"),
      resource, GLFormatCaps(), GL_TEXTURE_EXTERNAL_OES,
      /*array_slice=*/0);
  ASSERT_TRUE(backing);
  D3DImageBacking* backing_ptr = backing.get();
  auto factory_ref = shared_image_manager_.Register(std::move(backing),
                                                    memory_type_tracker_.get());
  // GL import must fail without caching an ANGLE texture.
  EXPECT_FALSE(
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox));
  EXPECT_FALSE(backing_ptr->angle_d3d11_texture_from_d3d12_for_testing());
}

// Test to check interaction between Gl and skia GL representations.
// We write to a GL texture using gl representation and then read from skia
// representation.
TEST_P(D3DImageBackingFactoryTest, GL_SkiaGL) {
  // Create a backing using mailbox.
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_GLES2_WRITE | SHARED_IMAGE_USAGE_DISPLAY_READ;
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  GLenum expected_target = GL_TEXTURE_2D;
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Create a GLTextureImageRepresentation.
  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  EXPECT_EQ(expected_target,
            gl_representation->GetTexturePassthrough()->target());

  std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
      scoped_access = gl_representation->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_TRUE(scoped_access);

  // Create an FBO.
  GLuint fbo = 0;
  gl::GLApi* api = gl::g_current_gl_context;
  api->glGenFramebuffersEXTFn(1, &fbo);
  api->glBindFramebufferEXTFn(GL_FRAMEBUFFER, fbo);

  // Attach the texture to FBO.
  api->glFramebufferTexture2DEXTFn(
      GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
      gl_representation->GetTexturePassthrough()->target(),
      gl_representation->GetTexturePassthrough()->service_id(), 0);

  // Set the clear color to green.
  api->glClearColorFn(0.0f, 1.0f, 0.0f, 1.0f);
  api->glClearFn(GL_COLOR_BUFFER_BIT);
  gl_representation->SetCleared();

  scoped_access.reset();
  gl_representation.reset();

  CheckSkiaPixels(mailbox, size, {0, 255, 0, 255});

  factory_ref.reset();
}

// Test to check interaction between Dawn and skia GL representations.
TEST_P(D3DImageBackingFactoryTest, Dawn_SkiaGL) {
  // Find a Dawn D3D12 adapter
  dawn::native::Instance instance;
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;
  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));

  // Create a backing using mailbox.
  const auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_WEBGPU_WRITE | SHARED_IMAGE_USAGE_DISPLAY_READ;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Clear the shared image to green using Dawn.
  {
    // Create a DawnImageRepresentation.
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);

    auto scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::RenderAttachment,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_access);

    wgpu::Texture texture(scoped_access->texture());

    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = texture.CreateView();
    color_desc.resolveTarget = nullptr;
    color_desc.loadOp = wgpu::LoadOp::Clear;
    color_desc.storeOp = wgpu::StoreOp::Store;
    color_desc.clearValue = {0, 255, 0, 255};

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &color_desc;
    renderPassDesc.depthStencilAttachment = nullptr;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);
  }

  CheckSkiaPixels(mailbox, size, {0, 255, 0, 255});
  factory_ref.reset();
}

void D3DImageBackingFactoryTest::CheckDawnPixels(
    DawnImageRepresentation::ScopedAccess* scoped_read_access,
    const wgpu::Instance& instance,
    const wgpu::Device& device,
    const gfx::Size& size,
    const std::vector<uint8_t>& expected_color) const {
  wgpu::Texture texture(scoped_read_access->texture());

  base::CheckedNumeric<size_t> width = size.width();
  base::CheckedNumeric<size_t> height = size.height();

  uint32_t buffer_stride = base::bits::AlignUp(width * 4, 256u).ValueOrDie<uint32_t>();
  size_t buffer_size = (height * buffer_stride).ValueOrDie<size_t>();

  wgpu::BufferDescriptor buffer_desc{
      .usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead,
      .size = buffer_size};
  wgpu::Buffer buffer = device.CreateBuffer(&buffer_desc);

  wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
  auto src =
      wgpu::TexelCopyTextureInfo{.texture = texture, .origin = {0, 0, 0}};
  auto dst = wgpu::TexelCopyBufferInfo{.layout = {.bytesPerRow = buffer_stride},
                                       .buffer = buffer};
  auto copy_size = wgpu::Extent3D{static_cast<uint32_t>(size.width()),
                                  static_cast<uint32_t>(size.height()), 1};
  encoder.CopyTextureToBuffer(&src, &dst, &copy_size);
  wgpu::CommandBuffer commands = encoder.Finish();

  wgpu::Queue queue = device.GetQueue();
  queue.Submit(1, &commands);

  wgpu::FutureWaitInfo wait_info{buffer.MapAsync(
      wgpu::MapMode::Read, 0, buffer_desc.size, wgpu::CallbackMode::WaitAnyOnly,
      [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
        ASSERT_EQ(status, wgpu::MapAsyncStatus::Success);
      })};
  wgpu::WaitStatus status =
      instance.WaitAny(1, &wait_info, std::numeric_limits<uint64_t>::max());
  DCHECK(status == wgpu::WaitStatus::Success);

  // SAFETY: buffer.GetConstMappedRange() returns a pointer to a mapped range
  // of size buffer_size.
  auto dst_pixels_span = UNSAFE_BUFFERS(
      base::span(reinterpret_cast<const uint8_t*>(buffer.GetConstMappedRange()),
                 buffer_size));
  for (size_t row = 0; row < static_cast<size_t>(size.height()); row++) {
    for (size_t col = 0; col < static_cast<size_t>(size.width()); col++) {
      // Compare the pixel values.
      auto pixel = dst_pixels_span.subspan(row * buffer_stride + col * 4u, 4u);
      EXPECT_EQ(pixel[0], expected_color[0]);
      EXPECT_EQ(pixel[1], expected_color[1]);
      EXPECT_EQ(pixel[2], expected_color[2]);
      EXPECT_EQ(pixel[3], expected_color[3]);
    }
  }
}

// Opens two Skia and two Dawn ScopedReadAccess and performs concurrent reads
// using both APIs.
void D3DImageBackingFactoryTest::DawnConcurrentReadTestHelper(
    const Mailbox& mailbox,
    const wgpu::Instance& instance,
    const wgpu::Device& device,
    const gfx::Size& size,
    const std::vector<uint8_t>& expected_color) {
  auto dawn_representation1 = shared_image_representation_factory_->ProduceDawn(
      mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
  ASSERT_TRUE(dawn_representation1);

  auto dawn_access1 = dawn_representation1->BeginScopedAccess(
      wgpu::TextureUsage::CopySrc,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  ASSERT_TRUE(dawn_access1);

  auto dawn_representation2 = shared_image_representation_factory_->ProduceDawn(
      mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
  ASSERT_TRUE(dawn_representation2);

  auto dawn_access2 = dawn_representation2->BeginScopedAccess(
      wgpu::TextureUsage::CopySrc,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  ASSERT_TRUE(dawn_access2);

  auto skia_representation1 = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_NE(skia_representation1, nullptr);

  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> skia_access1 =
      skia_representation1->BeginScopedReadAccess(nullptr, nullptr);
  EXPECT_TRUE(skia_access1);

  auto skia_representation2 = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_NE(skia_representation2, nullptr);

  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> skia_access2 =
      skia_representation2->BeginScopedReadAccess(nullptr, nullptr);
  EXPECT_TRUE(skia_access2);

  CheckDawnPixels(dawn_access1.get(), instance, device, size, expected_color);
  CheckDawnPixels(dawn_access2.get(), instance, device, size, expected_color);
  CheckSkiaPixels(skia_access1.get(), size, expected_color);
  CheckSkiaPixels(skia_access2.get(), size, expected_color);
}

TEST_P(D3DImageBackingFactoryTest, Dawn_ConcurrentReads) {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();
  if (!gfx::D3DSharedFence::IsSupported(d3d11_device.Get())) {
    GTEST_SKIP();
  }

  // Find a Dawn D3D12 adapter
  static constexpr auto kTimedWaitAny = wgpu::InstanceFeatureName::TimedWaitAny;
  wgpu::InstanceDescriptor instance_desc = {
      .requiredFeatureCount = 1,
      .requiredFeatures = &kTimedWaitAny,
  };
  dawn::native::Instance instance(&instance_desc);
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;
  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));

  // Create a backing using mailbox.
  const auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE |
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Clear to red using Skia.
  {
    auto skia_representation =
        shared_image_representation_factory_->ProduceSkia(mailbox,
                                                          context_state_);
    ASSERT_NE(skia_representation, nullptr);

    auto scoped_write_access = skia_representation->BeginScopedWriteAccess(
        /*begin_semaphores=*/nullptr, /*end_semaphores=*/nullptr,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    EXPECT_TRUE(scoped_write_access);

    SkCanvas* canvas = scoped_write_access->surface()->getCanvas();
    canvas->clear(SkColors::kRed);
    context_state_->FlushWriteAccess(scoped_write_access.get());
    // GraphiteD3D11 backend uses PersistentGraphiteDawnAccess executes a submit
    // in the flush, but the D3D12 backend does not, so we need to manually call
    // submit here.
    context_state_->SubmitIfNecessary(
        /*signal_semaphores=*/{},
        scoped_write_access->NeedGraphiteContextSubmit());

    skia_representation->SetCleared();
  }

  // Check if pixels are red using concurrent reads.
  DawnConcurrentReadTestHelper(mailbox, instance.Get(), device, size,
                               {255, 0, 0, 255});

  // Clear the shared image to green using Dawn.
  {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);

    auto scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::RenderAttachment,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(scoped_access);

    wgpu::Texture texture(scoped_access->texture());

    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = texture.CreateView();
    color_desc.resolveTarget = nullptr;
    color_desc.loadOp = wgpu::LoadOp::Clear;
    color_desc.storeOp = wgpu::StoreOp::Store;
    color_desc.clearValue = {0, 255, 0, 255};

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &color_desc;
    renderPassDesc.depthStencilAttachment = nullptr;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);
  }

  // Check if pixels are green using concurrent reads.
  DawnConcurrentReadTestHelper(mailbox, instance.Get(), device, size,
                               {0, 255, 0, 255});
}

// 1. Draw a color to texture through GL
// 2. Do not call SetCleared so we can test Dawn Lazy clear
// 3. Begin render pass in Dawn, but do not do anything
// 4. Verify through CheckSkiaPixel that GL drawn color not seen
TEST_P(D3DImageBackingFactoryTest, GL_Dawn_Skia_UnclearTexture) {
  // Create a backing using mailbox.
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_WRITE |
                                         SHARED_IMAGE_USAGE_DISPLAY_READ |
                                         SHARED_IMAGE_USAGE_WEBGPU_WRITE;
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  GLenum expected_target = GL_TEXTURE_2D;
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());
  {
    // Create a GLTextureImageRepresentation.
    auto gl_representation =
        shared_image_representation_factory_->ProduceGLTexturePassthrough(
            mailbox);
    EXPECT_EQ(expected_target,
              gl_representation->GetTexturePassthrough()->target());

    std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
        gl_scoped_access = gl_representation->BeginScopedAccess(
            GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
            SharedImageRepresentation::AllowUnclearedAccess::kYes);
    EXPECT_TRUE(gl_scoped_access);

    // Create an FBO.
    GLuint fbo = 0;
    gl::GLApi* api = gl::g_current_gl_context;
    api->glGenFramebuffersEXTFn(1, &fbo);
    api->glBindFramebufferEXTFn(GL_FRAMEBUFFER, fbo);

    // Attach the texture to FBO.
    api->glFramebufferTexture2DEXTFn(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        gl_representation->GetTexturePassthrough()->target(),
        gl_representation->GetTexturePassthrough()->service_id(), 0);

    // Set the clear color to green.
    api->glClearColorFn(0.0f, 1.0f, 0.0f, 1.0f);
    api->glClearFn(GL_COLOR_BUFFER_BIT);

    // Don't call SetCleared, we want to see if Dawn will lazy clear the texture
    EXPECT_FALSE(factory_ref->IsCleared());
  }

  // Find a Dawn D3D12 adapter
  dawn::native::Instance instance;
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;
  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));

  {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);

    auto dawn_scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::RenderAttachment,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(dawn_scoped_access);

    wgpu::Texture texture(dawn_scoped_access->texture());
    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = texture.CreateView();
    color_desc.resolveTarget = nullptr;
    color_desc.loadOp = wgpu::LoadOp::Load;
    color_desc.storeOp = wgpu::StoreOp::Store;

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &color_desc;
    renderPassDesc.depthStencilAttachment = nullptr;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);
  }

  // Check skia pixels returns black since texture was lazy cleared in Dawn
  EXPECT_TRUE(factory_ref->IsCleared());
  CheckSkiaPixels(mailbox, size, {0, 0, 0, 0});
  factory_ref.reset();
}

// 1. Draw  a color to texture through Dawn
// 2. Set the renderpass storeOp = Discard
// 3. Texture in Dawn will stay as uninitialized
// 3. Expect skia to fail to access the texture because texture is not
// initialized
TEST_P(D3DImageBackingFactoryTest, UnclearDawn_SkiaFails) {
  // Create a backing using mailbox.
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE;
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Find a Dawn D3D12 adapter
  dawn::native::Instance instance;
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;
  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));
  {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);

    auto dawn_scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::RenderAttachment,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(dawn_scoped_access);

    wgpu::Texture texture(dawn_scoped_access->texture());
    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = texture.CreateView();
    color_desc.resolveTarget = nullptr;
    color_desc.loadOp = wgpu::LoadOp::Clear;
    color_desc.storeOp = wgpu::StoreOp::Discard;
    color_desc.clearValue = {0, 255, 0, 255};

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &color_desc;
    renderPassDesc.depthStencilAttachment = nullptr;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);
  }

  EXPECT_FALSE(factory_ref->IsCleared());

  // Produce skia representation
  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_NE(skia_representation, nullptr);

  // Expect BeginScopedReadAccess to fail because sharedImage is uninitialized
  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
      scoped_read_access =
          skia_representation->BeginScopedReadAccess(nullptr, nullptr);
  EXPECT_EQ(scoped_read_access, nullptr);
}

// Regression test for crbug.com/577360270: queue.WriteTexture() sets Dawn's
// subresource initialized bit eagerly, while device.Destroy() drops the write.
// EndAccessDawn() must use SharedTextureMemoryEndAccessState::initialized so
// the backing stays uncleared and Skia refuses read access.
TEST_P(D3DImageBackingFactoryTest,
       DawnWriteTextureDestroyBeforeEndAccess_SkiaFails) {
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      CreateSharedImage(SHARED_IMAGE_USAGE_DISPLAY_READ |
                        SHARED_IMAGE_USAGE_WEBGPU_WRITE);
  ASSERT_NE(factory_ref, nullptr);

  wgpu::Device device = CreateDawnD3D12Device();
  ASSERT_NE(device, nullptr);
  {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            factory_ref->mailbox(), device, wgpu::BackendType::D3D12, {},
            context_state_);
    ASSERT_TRUE(dawn_representation);

    auto dawn_scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::CopyDst,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(dawn_scoped_access);

    wgpu::Texture texture(dawn_scoped_access->texture());
    const std::array<uint8_t, 4> write_data = {0, 255, 0, 255};
    wgpu::TexelCopyTextureInfo dst = {
        .texture = texture,
    };
    wgpu::TexelCopyBufferLayout data_layout = {
        .bytesPerRow = 4,
        .rowsPerImage = 1,
    };
    wgpu::Extent3D write_size = {1, 1, 1};
    device.GetQueue().WriteTexture(&dst, write_data.data(), write_data.size(),
                                   &data_layout, &write_size);

    // Destroy the device before ending access so the passive WriteTexture copy
    // is discarded without executing.
    device.Destroy();
  }

  EXPECT_FALSE(factory_ref->IsCleared());

  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      factory_ref->mailbox(), context_state_);
  ASSERT_NE(skia_representation, nullptr);

  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
      scoped_read_access =
          skia_representation->BeginScopedReadAccess(nullptr, nullptr);
  EXPECT_EQ(scoped_read_access, nullptr);
}

// Test that Skia trying to access uninitialized SharedImage will fail
TEST_P(D3DImageBackingFactoryTest, SkiaAccessFirstFails) {
  // Create a mailbox.
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage = GetDisplayReadUsage();
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Produce skia representation
  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_NE(skia_representation, nullptr);
  EXPECT_FALSE(skia_representation->IsCleared());

  // Expect BeginScopedReadAccess to fail because sharedImage is uninitialized
  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
      scoped_read_access =
          skia_representation->BeginScopedReadAccess(nullptr, nullptr);
  EXPECT_EQ(scoped_read_access, nullptr);
}

TEST_P(D3DImageBackingFactoryTest, CreateFromPixelData) {
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage = GetDisplayReadUsage();
  const std::vector<uint8_t> pixel_data = {0x01, 0x02, 0x03, 0x04};
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      /*is_thread_safe=*/false, base::span<const uint8_t>(pixel_data));
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  CheckSkiaPixels(mailbox, size, pixel_data);
}

TEST_P(D3DImageBackingFactoryTest, CreateFromPixelDataWithoutInitialData) {
  GpuDriverBugWorkarounds workarounds;
  workarounds.dont_use_d3d11_initial_data = true;
  D3DImageBackingFactory factory_with_workaround(
      shared_image_factory_->GetDeviceForTesting(),
      shared_image_manager_.dxgi_shared_handle_manager(), GLFormatCaps(),
      workarounds);

  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(2, 3);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage = GetDisplayReadUsage();
  const std::vector<uint8_t> pixel_data = {
      0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C,
      0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
  auto backing = factory_with_workaround.CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      /*is_thread_safe=*/false, base::span<const uint8_t>(pixel_data));
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_NE(skia_representation, nullptr);
  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
      scoped_read_access =
          skia_representation->BeginScopedReadAccess(nullptr, nullptr);
  ASSERT_TRUE(scoped_read_access);
  auto sk_image = scoped_read_access->CreateSkImage(context_state_.get());
  ASSERT_NE(sk_image, nullptr);
  const SkImageInfo dst_info =
      SkImageInfo::Make(size.width(), size.height(), kRGBA_8888_SkColorType,
                        kOpaque_SkAlphaType, nullptr);
  std::vector<uint8_t> dst_pixels(pixel_data.size());
  EXPECT_TRUE(ReadPixels(scoped_read_access.get(), sk_image, dst_info,
                         dst_pixels.data(), dst_info.minRowBytes(), 0, 0));
  EXPECT_EQ(dst_pixels, pixel_data);
}

void D3DImageBackingFactoryTest::RunCreateSharedImageFromHandleTest(
    DXGI_FORMAT dxgi_format) {
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  // This function tests concurrent GL reads of two SharedImages created from
  // the underlying handle.
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_DISPLAY_READ;
  const GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  const SkAlphaType alpha_type = kPremul_SkAlphaType;

  EXPECT_TRUE(shared_image_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::DXGI_SHARED_HANDLE,
      GrContextType::kGL, /*pixel_data=*/{}));

  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();

  D3D11_TEXTURE2D_DESC desc;
  desc.Width = size.width();
  desc.Height = size.height();
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = dxgi_format;
  desc.SampleDesc.Count = 1;
  desc.SampleDesc.Quality = 0;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  desc.CPUAccessFlags = 0;
  desc.MiscFlags =
      D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
  HRESULT hr = d3d11_device->CreateTexture2D(&desc, nullptr, &d3d11_texture);
  ASSERT_EQ(hr, S_OK);

  Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
  hr = d3d11_texture.As(&dxgi_resource);
  ASSERT_EQ(hr, S_OK);

  HANDLE shared_handle;
  hr = dxgi_resource->CreateSharedHandle(
      nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
      &shared_handle);
  ASSERT_EQ(hr, S_OK);

  gfx::GpuMemoryBufferHandle gpu_memory_buffer_handle{
      gfx::DXGIHandle(base::win::ScopedHandle(shared_handle))};

  // Clone before moving the handle in CreateSharedImage.
  auto dup_handle = gpu_memory_buffer_handle.Clone();

  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      /*is_thread_safe=*/false, std::move(gpu_memory_buffer_handle));
  ASSERT_NE(backing, nullptr);

  EXPECT_EQ(backing->format(), format);
  EXPECT_EQ(backing->size(), size);
  EXPECT_EQ(backing->color_space(), color_space);
  EXPECT_EQ(backing->surface_origin(), surface_origin);
  EXPECT_EQ(backing->alpha_type(), alpha_type);
  EXPECT_EQ(backing->mailbox(), mailbox);
  EXPECT_TRUE(backing->IsCleared());

  D3DImageBacking* backing_d3d = static_cast<D3DImageBacking*>(backing.get());
  EXPECT_EQ(
      backing_d3d->dxgi_shared_handle_state_for_testing()->GetSharedHandle(),
      shared_handle);

  // Check that a second backing created from the duplicated handle shares the
  // shared handle state and texture with the first backing.
  auto dup_mailbox = Mailbox::Generate();
  auto dup_backing = shared_image_factory_->CreateSharedImage(
      dup_mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      /*is_thread_safe=*/false, std::move(dup_handle));
  ASSERT_NE(dup_backing, nullptr);

  EXPECT_EQ(dup_backing->format(), format);
  EXPECT_EQ(dup_backing->size(), size);
  EXPECT_EQ(dup_backing->color_space(), color_space);
  EXPECT_EQ(dup_backing->surface_origin(), surface_origin);
  EXPECT_EQ(dup_backing->alpha_type(), alpha_type);
  EXPECT_EQ(dup_backing->mailbox(), dup_mailbox);
  EXPECT_TRUE(dup_backing->IsCleared());

  D3DImageBacking* dup_backing_d3d =
      static_cast<D3DImageBacking*>(dup_backing.get());
  EXPECT_EQ(dup_backing_d3d->dxgi_shared_handle_state_for_testing(),
            backing_d3d->dxgi_shared_handle_state_for_testing());
  EXPECT_EQ(dup_backing_d3d->d3d11_texture_for_testing(),
            backing_d3d->d3d11_texture_for_testing());

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  std::unique_ptr<SharedImageRepresentationFactoryRef> dup_factory_ref =
      shared_image_manager_.Register(std::move(dup_backing),
                                     memory_type_tracker_.get());

  // Check that concurrent read access using the duplicated handle works.
  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  EXPECT_TRUE(gl_representation);

  std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
      scoped_access = gl_representation->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_TRUE(scoped_access);

  auto dup_gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          dup_mailbox);
  EXPECT_TRUE(dup_gl_representation);

  std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
      dup_scoped_access = dup_gl_representation->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_TRUE(dup_scoped_access);
}

TEST_P(D3DImageBackingFactoryTest, CreateSharedImageFromHandleFormatUNORM) {
  RunCreateSharedImageFromHandleTest(DXGI_FORMAT_R8G8B8A8_UNORM);
}

TEST_P(D3DImageBackingFactoryTest, CreateSharedImageFromHandleFormatTYPELESS) {
  RunCreateSharedImageFromHandleTest(DXGI_FORMAT_R8G8B8A8_TYPELESS);
}

TEST_P(D3DImageBackingFactoryTest, InvalidExternalFence) {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();
  if (!gfx::D3DSharedFence::IsSupported(d3d11_device.Get())) {
    GTEST_SKIP();
  }

  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_DISPLAY_READ;

  D3D11_TEXTURE2D_DESC desc;
  desc.Width = size.width();
  desc.Height = size.height();
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.SampleDesc.Quality = 0;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  desc.CPUAccessFlags = 0;
  desc.MiscFlags =
      D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
  HRESULT hr = d3d11_device->CreateTexture2D(&desc, nullptr, &d3d11_texture);
  ASSERT_EQ(hr, S_OK);

  Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
  hr = d3d11_texture.As(&dxgi_resource);
  ASSERT_EQ(hr, S_OK);

  HANDLE shared_handle;
  hr = dxgi_resource->CreateSharedHandle(
      nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
      &shared_handle);
  ASSERT_EQ(hr, S_OK);

  gfx::GpuMemoryBufferHandle gmb_handle{
      gfx::DXGIHandle(base::win::ScopedHandle(shared_handle))};

  auto mailbox = Mailbox::Generate();
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      SharedImageInfo(format, size, color_space, kTopLeft_GrSurfaceOrigin,
                      kPremul_SkAlphaType, usage, "TestLabel"),
      /*is_thread_safe=*/false, std::move(gmb_handle));
  ASSERT_NE(backing, nullptr);

  D3DImageBacking* d3d_backing = static_cast<D3DImageBacking*>(backing.get());

  // Create a dummy event handle to use as an invalid fence handle.
  HANDLE dummy_handle = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
  ASSERT_NE(dummy_handle, nullptr);
  auto invalid_fence = gfx::D3DSharedFence::CreateFromScopedHandle(
      base::win::ScopedHandle(dummy_handle), gfx::DXGIHandleToken());

  // Inject the invalid fence.
  d3d_backing->UpdateExternalFence(invalid_fence);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Produce a representation and try to BeginAccess.
  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  ASSERT_TRUE(gl_representation);

  // BeginAccess should fail because GetPendingWaitFences will fail on the
  // invalid fence.
  std::unique_ptr<GLTexturePassthroughImageRepresentation::ScopedAccess>
      scoped_access = gl_representation->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_FALSE(scoped_access);
}

void D3DImageBackingFactoryTest::RunVideoEndAccessFenceTest(
    bool use_compound_backing) {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();
  if (!gfx::D3DSharedFence::IsSupported(d3d11_device.Get())) {
    GTEST_SKIP();
  }

  constexpr gfx::Size size(32, 32);
  D3D11_TEXTURE2D_DESC desc = {
      .Width = size.width(),
      .Height = size.height(),
      .MipLevels = 1,
      .ArraySize = 1,
      .Format = DXGI_FORMAT_B8G8R8A8_UNORM,
      .SampleDesc = {.Count = 1},
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
      .MiscFlags =
          D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED,
  };
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  ASSERT_HRESULT_SUCCEEDED(
      d3d11_device->CreateTexture2D(&desc, nullptr, &texture));

  Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
  ASSERT_HRESULT_SUCCEEDED(texture.As(&dxgi_resource));
  HANDLE shared_handle = nullptr;
  ASSERT_HRESULT_SUCCEEDED(dxgi_resource->CreateSharedHandle(
      nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
      &shared_handle));

  const Mailbox mailbox = Mailbox::Generate();
  gfx::GpuMemoryBufferHandle gmb_handle{
      gfx::DXGIHandle(base::win::ScopedHandle(shared_handle))};
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      SharedImageInfo(
          viz::SinglePlaneFormat::kBGRA_8888, size,
          gfx::ColorSpace::CreateSRGB(), kTopLeft_GrSurfaceOrigin,
          kPremul_SkAlphaType,
          SHARED_IMAGE_USAGE_VIDEO_DECODE | SHARED_IMAGE_USAGE_GLES2_READ,
          "VideoEndAccessFence"),
      /*is_thread_safe=*/false, std::move(gmb_handle));
  ASSERT_TRUE(backing);

  if (use_compound_backing) {
    backing = CompoundImageBacking::CreateSingleElement(std::move(backing),
                                                        copy_manager_);
  }

  backing->SetCleared();
  auto shared_image_ref = shared_image_manager_.Register(
      std::move(backing), memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  auto video_representation = shared_image_manager_.ProduceVideo(
      d3d11_device, mailbox, memory_type_tracker_.get());
  ASSERT_TRUE(video_representation);
  auto write_access = video_representation->BeginScopedWriteAccess();
  ASSERT_TRUE(write_access);

  HANDLE dummy_handle = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
  ASSERT_NE(dummy_handle, nullptr);
  write_access->SetEndAccessFence(gfx::D3DSharedFence::CreateFromScopedHandle(
      base::win::ScopedHandle(dummy_handle), gfx::DXGIHandleToken()));
  write_access.reset();

  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  ASSERT_TRUE(gl_representation);
  auto read_access = gl_representation->BeginScopedAccess(
      GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  // The read access should fail because the video end-access fence has not been
  // signaled yet.
  EXPECT_FALSE(read_access);
}

// Verifies that video end-access fences are waited on by subsequent readers.
TEST_P(D3DImageBackingFactoryTest, VideoEndAccessFence) {
  RunVideoEndAccessFenceTest(/*use_compound_backing=*/false);
}

// Verifies that compound video representations forward end-access fences.
TEST_P(D3DImageBackingFactoryTest, CompoundVideoEndAccessFence) {
  RunVideoEndAccessFenceTest(/*use_compound_backing=*/true);
}

// Tests that writing to a Skia representation of a D3DImageBacking created
// from a shared handle is reflected in a second backing created from the
// same handle.
TEST_P(D3DImageBackingFactoryTest, SkiaWriteReadWithSharedHandle) {
  // TODO(crbug.com/545230727): Enable once sharing a texture opened from a DXGI
  // shared handle with D3D12 is supported for the Graphite-Dawn D3D12 backend.
  // D3D11On12 cannot unwrap a texture it did not create, so the unwrap fails
  // with E_INVALIDARG.
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "Sharing a texture opened from a DXGI shared handle with "
                    "D3D12 is not implemented";
  }

  auto mailbox1 = Mailbox::Generate();
  auto mailbox2 = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
  const GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  const SkAlphaType alpha_type = kPremul_SkAlphaType;

  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();

  D3D11_TEXTURE2D_DESC desc;
  desc.Width = size.width();
  desc.Height = size.height();
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.SampleDesc.Quality = 0;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  desc.CPUAccessFlags = 0;
  desc.MiscFlags =
      D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
  HRESULT hr = d3d11_device->CreateTexture2D(&desc, nullptr, &d3d11_texture);
  ASSERT_EQ(hr, S_OK);

  Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
  hr = d3d11_texture.As(&dxgi_resource);
  ASSERT_EQ(hr, S_OK);

  HANDLE shared_handle;
  hr = dxgi_resource->CreateSharedHandle(
      nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
      &shared_handle);
  ASSERT_EQ(hr, S_OK);

  gfx::GpuMemoryBufferHandle handle1{
      gfx::DXGIHandle(base::win::ScopedHandle(shared_handle))};
  auto handle2 = handle1.Clone();

  auto backing1 = shared_image_factory_->CreateSharedImage(
      mailbox1,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      /*is_thread_safe=*/false, std::move(handle1));
  ASSERT_TRUE(backing1);
  auto backing2 = shared_image_factory_->CreateSharedImage(
      mailbox2,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      /*is_thread_safe=*/false, std::move(handle2));
  ASSERT_TRUE(backing2);

  D3DImageBacking* backing1_d3d = static_cast<D3DImageBacking*>(backing1.get());
  D3DImageBacking* backing2_d3d = static_cast<D3DImageBacking*>(backing2.get());
  ASSERT_EQ(backing1_d3d->dxgi_shared_handle_state_for_testing(),
            backing2_d3d->dxgi_shared_handle_state_for_testing());

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref1 =
      shared_image_manager_.Register(std::move(backing1),
                                     memory_type_tracker_.get());
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref2 =
      shared_image_manager_.Register(std::move(backing2),
                                     memory_type_tracker_.get());

  // Write blue to the first backing.
  {
    auto skia_representation1 =
        shared_image_representation_factory_->ProduceSkia(mailbox1,
                                                          context_state_);
    ASSERT_TRUE(skia_representation1);
    auto scoped_write_access = skia_representation1->BeginScopedWriteAccess(
        /*begin_semaphores=*/nullptr, /*end_semaphores=*/nullptr,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_write_access);

    SkCanvas* canvas = scoped_write_access->surface()->getCanvas();
    canvas->clear(SkColors::kBlue);
    context_state_->FlushWriteAccess(scoped_write_access.get());
    context_state_->SubmitIfNecessary({}, true);
    skia_representation1->SetCleared();
  }

  // Read from the second backing and check that it is blue.
  CheckSkiaPixels(mailbox2, size, {0, 0, 255, 255});
}

// Test to check external image stored in the backing can be reused
TEST_P(D3DImageBackingFactoryTest, Dawn_ReuseExternalImage) {
  // Create a backing using mailbox.
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE;
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Find a Dawn D3D12 adapter
  dawn::native::Instance instance;
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;
  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));

  const wgpu::TextureUsage texture_usage = wgpu::TextureUsage::RenderAttachment;

  // Create the first Dawn texture then clear it to green.
  {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);

    auto scoped_access = dawn_representation->BeginScopedAccess(
        texture_usage, SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_access);

    wgpu::Texture texture(scoped_access->texture());

    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = texture.CreateView();
    color_desc.resolveTarget = nullptr;
    color_desc.loadOp = wgpu::LoadOp::Clear;
    color_desc.storeOp = wgpu::StoreOp::Store;
    color_desc.clearValue = {0, 255, 0, 255};

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &color_desc;
    renderPassDesc.depthStencilAttachment = nullptr;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);
  }

  CheckSkiaPixels(mailbox, size, {0, 255, 0, 255});

  // Create another Dawn texture then clear it with another color.
  {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);

    // Check again that the texture is still green
    CheckSkiaPixels(mailbox, size, {0, 255, 0, 255});

    auto scoped_access = dawn_representation->BeginScopedAccess(
        texture_usage, SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_access);

    wgpu::Texture texture(scoped_access->texture());

    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = texture.CreateView();
    color_desc.resolveTarget = nullptr;
    color_desc.loadOp = wgpu::LoadOp::Clear;
    color_desc.storeOp = wgpu::StoreOp::Store;
    color_desc.clearValue = {255, 0, 0, 255};

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &color_desc;
    renderPassDesc.depthStencilAttachment = nullptr;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);
  }

  CheckSkiaPixels(mailbox, size, {255, 0, 0, 255});

  factory_ref.reset();
}

// Check if making Dawn have the last ref works without a current GL context.
TEST_P(D3DImageBackingFactoryTest, Dawn_HasLastRef) {
  // Create a backing using mailbox.
  auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(1, 1);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_WEBGPU_READ;
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  // Find a Dawn D3D12 adapter
  dawn::native::Instance instance;
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;
  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));
  auto dawn_representation = shared_image_representation_factory_->ProduceDawn(
      mailbox, device, wgpu::BackendType::D3D12, {}, context_state_);
  ASSERT_NE(dawn_representation, nullptr);

  // Creating the Skia representation will also create a temporary GL texture.
  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_NE(skia_representation, nullptr);

  // Drop Skia representation and factory ref so that the Dawn representation
  // has the last ref.
  skia_representation.reset();
  factory_ref.reset();

  // Ensure no GL context is current.
  context_->ReleaseCurrent(surface_.get());

  // This shouldn't crash due to no GL context being current.
  dawn_representation.reset();

  // Make context current so that it can be destroyed.
  context_->MakeCurrent(surface_.get());
}

std::unique_ptr<SharedImageRepresentationFactoryRef>
D3DImageBackingFactoryTest::CreateVideoImage(const gfx::Size& size,
                                             uint8_t y_fill_value,
                                             uint8_t u_fill_value,
                                             uint8_t v_fill_value,
                                             bool use_shared_handle,
                                             bool use_factory) {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();

  const size_t kDataSize = size.width() * size.height() * 3 / 2;

  std::vector<uint8_t> video_data(kDataSize);
  FillNV12(video_data.data(), size, y_fill_value, u_fill_value, v_fill_value);

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = static_cast<const void*>(video_data.data());
  data.SysMemPitch = static_cast<UINT>(size.width());

  CD3D11_TEXTURE2D_DESC desc(DXGI_FORMAT_NV12, size.width(), size.height(), 1,
                             1, D3D11_BIND_SHADER_RESOURCE);
  if (use_shared_handle) {
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
                     D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
  }

  Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
  HRESULT hr = d3d11_device->CreateTexture2D(&desc, &data, &d3d11_texture);
  if (FAILED(hr))
    return {};

  if (context_state_->IsGraphiteDawnD3D12()) {
    // The texture is created and filled on Graphite's D3D11On12 device, which
    // is not the device that reads it back (e.g. ANGLE reads it through the
    // shared handle). The initial data upload is only queued on this device's
    // immediate context, so submit it before another device can observe it.
    // TODO(crbug.com/547997743): Extend the tests using this util to test
    // reading the textures via Dawn.
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
    d3d11_device->GetImmediateContext(&device_context);
    device_context->Flush();
  }

  // The video tests read from the created SharedImages via GL.
  gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_VIDEO_DECODE |
      gpu::SHARED_IMAGE_USAGE_GLES2_READ | gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;

  base::win::ScopedHandle shared_handle;
  if (use_shared_handle) {
    Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
    hr = d3d11_texture.As(&dxgi_resource);
    DCHECK_EQ(hr, S_OK);

    HANDLE handle = nullptr;
    hr = dxgi_resource->CreateSharedHandle(
        nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
        nullptr, &handle);
    if (FAILED(hr))
      return {};

    shared_handle.Set(handle);
    DCHECK(shared_handle.is_valid());

    // TODO(dawn:551): Extend the tests using this util to test reading the
    // textures via Dawn.
    usage |= gpu::SHARED_IMAGE_USAGE_WEBGPU_READ;
  }

  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();
  std::unique_ptr<SharedImageBacking> shared_image_backing;
  if (use_factory) {
    gfx::GpuMemoryBufferHandle gmb_handle(
        gfx::DXGIHandle(std::move(shared_handle)));
    DCHECK(gmb_handle.dxgi_handle().IsValid());

    shared_image_backing = shared_image_factory_->CreateSharedImage(
        mailbox,
        {viz::MultiPlaneFormat::kNV12, size, gfx::ColorSpace(),
         kTopLeft_GrSurfaceOrigin, kUnpremul_SkAlphaType, usage, "TestLabel"},
        /*is_thread_safe=*/false, std::move(gmb_handle));
    if (!shared_image_backing) {
      return {};
    }
  } else {
    scoped_refptr<DXGISharedHandleState> dxgi_shared_handle_state;
    if (use_shared_handle) {
      dxgi_shared_handle_state =
          shared_image_manager_.dxgi_shared_handle_manager()
              ->CreateAnonymousSharedHandleState(std::move(shared_handle),
                                                 d3d11_texture);
    }
    shared_image_backing = D3DImageBacking::Create(
        mailbox,
        SharedImageInfo(viz::MultiPlaneFormat::kNV12, size, gfx::ColorSpace(),
                        kTopLeft_GrSurfaceOrigin, kUnpremul_SkAlphaType, usage,
                        "TestLabel"),
        d3d11_texture, std::move(dxgi_shared_handle_state),
        context_state_->GetGLFormatCaps(), GL_TEXTURE_EXTERNAL_OES,
        /*array_slice=*/0);
    // Need to clear the backing created with shared handle.
    shared_image_backing->SetCleared();
  }

  auto& backing = shared_image_backing;
  EXPECT_EQ(backing->mailbox(), mailbox);
  EXPECT_EQ(backing->size(), size);
  EXPECT_EQ(backing->format(), viz::MultiPlaneFormat::kNV12);
  EXPECT_EQ(backing->color_space(), gfx::ColorSpace());
  EXPECT_EQ(backing->surface_origin(), kTopLeft_GrSurfaceOrigin);
  EXPECT_EQ(backing->alpha_type(), kUnpremul_SkAlphaType);
  EXPECT_EQ(backing->usage(), usage);
  EXPECT_TRUE(backing->IsCleared());

  auto shared_image_ref = shared_image_manager_.Register(
      std::move(backing), memory_type_tracker_.get());

  return shared_image_ref;
}

void D3DImageBackingFactoryTest::RunVideoTest(bool use_shared_handle,
                                              bool use_factory) {
  // This test reads the video texture through GL. Without a shared handle that
  // is only possible when the texture belongs to ANGLE's D3D11 device, which is
  // not the case when Graphite runs on D3D12 and the factory uses a D3D11On12
  // device.
  // TODO(crbug.com/425864542): Enable this case without a shared handle.
  if (!use_shared_handle && shared_image_factory_->GetDeviceForTesting() !=
                                gl::QueryD3D11DeviceObjectFromANGLE()) {
    GTEST_SKIP() << "Video texture is not accessible from ANGLE's D3D11 device "
                    "without a shared handle";
  }

  const gfx::Size size(32, 32);

  const uint8_t kYFillValue = 0x12;
  const uint8_t kUFillValue = 0x23;
  const uint8_t kVFillValue = 0x34;

  auto shared_image_ref =
      CreateVideoImage(size, kYFillValue, kUFillValue, kVFillValue,
                       use_shared_handle, use_factory);
  ASSERT_TRUE(shared_image_ref);

  // Setup GL shaders, framebuffers, uniforms, etc.
  static const char* kVideoFragmentShaderSrcTextureExternal =
      "#extension GL_OES_EGL_image_external : require\n"
      "precision mediump float;\n"
      "uniform samplerExternalOES u_texture_y;\n"
      "uniform samplerExternalOES u_texture_uv;\n"
      "varying vec2 v_texCoord;\n"
      "void main() {\n"
      "  gl_FragColor.r = texture2D(u_texture_y, v_texCoord).r;\n"
      "  gl_FragColor.gb = texture2D(u_texture_uv, v_texCoord).rg;\n"
      "  gl_FragColor.a = 1.0;\n"
      "}\n";
  static const char* kVideoFragmentShaderSrcTexture2D =
      "precision mediump float;\n"
      "uniform sampler2D u_texture_y;\n"
      "uniform sampler2D u_texture_uv;\n"
      "varying vec2 v_texCoord;\n"
      "void main() {\n"
      "  gl_FragColor.r = texture2D(u_texture_y, v_texCoord).r;\n"
      "  gl_FragColor.gb = texture2D(u_texture_uv, v_texCoord).rg;\n"
      "  gl_FragColor.a = 1.0;\n"
      "}\n";

  gl::GLApi* api = gl::g_current_gl_context;

  GLint status = 0;
  GLuint vertex_shader = api->glCreateShaderFn(GL_VERTEX_SHADER);
  SCOPED_GL_CLEANUP_VAR(api, DeleteShader, vertex_shader);
  ASSERT_NE(vertex_shader, 0u);
  api->glShaderSourceFn(vertex_shader, 1, &kVertexShaderSrc, nullptr);
  api->glCompileShaderFn(vertex_shader);
  api->glGetShaderivFn(vertex_shader, GL_COMPILE_STATUS, &status);
  ASSERT_NE(status, 0);

  GLuint fragment_shader = api->glCreateShaderFn(GL_FRAGMENT_SHADER);
  SCOPED_GL_CLEANUP_VAR(api, DeleteShader, fragment_shader);
  ASSERT_NE(fragment_shader, 0u);
  api->glShaderSourceFn(fragment_shader, 1,
                        use_factory ? &kVideoFragmentShaderSrcTexture2D
                                    : &kVideoFragmentShaderSrcTextureExternal,
                        nullptr);
  api->glCompileShaderFn(fragment_shader);
  api->glGetShaderivFn(fragment_shader, GL_COMPILE_STATUS, &status);
  ASSERT_NE(status, 0);

  GLuint program = api->glCreateProgramFn();
  ASSERT_NE(program, 0u);
  SCOPED_GL_CLEANUP_VAR(api, DeleteProgram, program);
  api->glAttachShaderFn(program, vertex_shader);
  api->glAttachShaderFn(program, fragment_shader);
  api->glLinkProgramFn(program);
  api->glGetProgramivFn(program, GL_LINK_STATUS, &status);
  ASSERT_NE(status, 0);

  GLint vertex_location = api->glGetAttribLocationFn(program, "a_position");
  ASSERT_NE(vertex_location, -1);

  GLint y_texture_location =
      api->glGetUniformLocationFn(program, "u_texture_y");
  ASSERT_NE(y_texture_location, -1);

  GLint uv_texture_location =
      api->glGetUniformLocationFn(program, "u_texture_uv");
  ASSERT_NE(uv_texture_location, -1);

  GLuint fbo, renderbuffer = 0u;
  api->glGenFramebuffersEXTFn(1, &fbo);
  ASSERT_NE(fbo, 0u);
  SCOPED_GL_CLEANUP_PTR(api, DeleteFramebuffersEXT, 1, fbo);
  api->glBindFramebufferEXTFn(GL_FRAMEBUFFER, fbo);

  api->glGenRenderbuffersEXTFn(1, &renderbuffer);
  ASSERT_NE(renderbuffer, 0u);
  SCOPED_GL_CLEANUP_PTR(api, DeleteRenderbuffersEXT, 1, renderbuffer);
  api->glBindRenderbufferEXTFn(GL_RENDERBUFFER, renderbuffer);

  api->glRenderbufferStorageEXTFn(GL_RENDERBUFFER, GL_RGBA8_OES, size.width(),
                                  size.height());
  api->glFramebufferRenderbufferEXTFn(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                      GL_RENDERBUFFER, renderbuffer);
  ASSERT_EQ(api->glCheckFramebufferStatusEXTFn(GL_FRAMEBUFFER),
            static_cast<unsigned>(GL_FRAMEBUFFER_COMPLETE));

  // Set the clear color to green.
  api->glViewportFn(0, 0, size.width(), size.height());
  api->glClearColorFn(0.0f, 1.0f, 0.0f, 1.0f);
  api->glClearFn(GL_COLOR_BUFFER_BIT);

  GLuint vbo = 0u;
  api->glGenBuffersARBFn(1, &vbo);
  ASSERT_NE(vbo, 0u);
  SCOPED_GL_CLEANUP_PTR(api, DeleteBuffersARB, 1, vbo);
  api->glBindBufferFn(GL_ARRAY_BUFFER, vbo);
  static const float vertices[] = {
      1.0f, 1.0f, -1.0f, 1.0f,  -1.0f, -1.0f,
      1.0f, 1.0f, -1.0f, -1.0f, 1.0f,  -1.0f,
  };
  api->glBufferDataFn(GL_ARRAY_BUFFER, sizeof(vertices), vertices,
                      GL_STATIC_DRAW);

  ASSERT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));

  // Create the representations for the planes, get the texture ids, bind to
  // samplers, and draw.
  auto texture =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          shared_image_ref->mailbox());
  ASSERT_NE(texture, nullptr);

  auto texture_access = texture->BeginScopedAccess(
      GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  ASSERT_NE(texture_access, nullptr);

  api->glActiveTextureFn(GL_TEXTURE0);
  api->glBindTextureFn(
      use_factory ? GL_TEXTURE_2D : GL_TEXTURE_EXTERNAL_OES,
      texture->GetTexturePassthrough(/*plane_index=*/0)->service_id());
  ASSERT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));

  api->glActiveTextureFn(GL_TEXTURE1);
  api->glBindTextureFn(
      use_factory ? GL_TEXTURE_2D : GL_TEXTURE_EXTERNAL_OES,
      texture->GetTexturePassthrough(/*plane_index=*/1)->service_id());
  ASSERT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));

  api->glUseProgramFn(program);

  api->glEnableVertexAttribArrayFn(vertex_location);
  api->glVertexAttribPointerFn(vertex_location, 2, GL_FLOAT, GL_FALSE, 0,
                               nullptr);

  api->glUniform1iFn(y_texture_location, 0);
  api->glUniform1iFn(uv_texture_location, 1);

  api->glDrawArraysFn(GL_TRIANGLES, 0, 6);
  ASSERT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));

  GLubyte pixel_color[4];
  api->glReadPixelsFn(size.width() / 2, size.height() / 2, 1, 1, GL_RGBA,
                      GL_UNSIGNED_BYTE, pixel_color);
  EXPECT_EQ(kYFillValue, pixel_color[0]);
  EXPECT_EQ(kUFillValue, pixel_color[1]);
  EXPECT_EQ(kVFillValue, pixel_color[2]);
  EXPECT_EQ(255, pixel_color[3]);
  // TODO(dawn:551): Test Dawn access after multi-planar support lands in Dawn.
}

TEST_P(D3DImageBackingFactoryTest, CreateFromVideoTexture) {
  RunVideoTest(/*use_shared_handle=*/false, /*use_factory=*/false);
}

TEST_P(D3DImageBackingFactoryTest, CreateFromVideoTextureSharedHandle) {
  RunVideoTest(/*use_shared_handle=*/true, /*use_factory=*/false);
}

// Validates that a Dawn representation is successfully created in a Graphite
// D3D12 context for a D3D11 texture with a keyed mutex.
TEST_P(D3DImageBackingFactoryTest, KeyedMutexTextureSupportsDawnD3D12Access) {
  if (!context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "This test requires the Graphite-Dawn D3D12 backend";
  }

  // Create a texture with the keyed mutex flag set.
  constexpr gfx::Size size(32, 32);
  D3D11_TEXTURE2D_DESC desc = {
      .Width = size.width(),
      .Height = size.height(),
      .MipLevels = 1,
      .ArraySize = 1,
      .Format = DXGI_FORMAT_NV12,
      .SampleDesc = {.Count = 1},
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE,
      .MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
                   D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX,
  };
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  ASSERT_HRESULT_SUCCEEDED(
      shared_image_factory_->GetDeviceForTesting()->CreateTexture2D(
          &desc, /*pInitialData=*/nullptr, &texture));

  Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
  ASSERT_HRESULT_SUCCEEDED(texture.As(&dxgi_resource));
  HANDLE handle = nullptr;
  ASSERT_HRESULT_SUCCEEDED(dxgi_resource->CreateSharedHandle(
      nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
      &handle));
  auto shared_handle_state = shared_image_manager_.dxgi_shared_handle_manager()
                                 ->CreateAnonymousSharedHandleState(
                                     base::win::ScopedHandle(handle), texture);
  ASSERT_TRUE(shared_handle_state);

  const Mailbox mailbox = Mailbox::Generate();
  auto backing = D3DImageBacking::Create(
      mailbox,
      SharedImageInfo(
          viz::MultiPlaneFormat::kNV12, size, gfx::ColorSpace(),
          kTopLeft_GrSurfaceOrigin, kUnpremul_SkAlphaType,
          SHARED_IMAGE_USAGE_VIDEO_DECODE | SHARED_IMAGE_USAGE_WEBGPU_READ,
          "KeyedMutexVideoTexture"),
      std::move(texture), std::move(shared_handle_state),
      context_state_->GetGLFormatCaps(), GL_TEXTURE_EXTERNAL_OES,
      /*array_slice=*/0);
  ASSERT_TRUE(backing);
  backing->SetCleared();
  auto shared_image_ref = shared_image_manager_.Register(
      std::move(backing), memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  auto dawn_representation = shared_image_representation_factory_->ProduceDawn(
      mailbox, context_state_->dawn_context_provider()->GetDevice(),
      wgpu::BackendType::D3D12, {}, context_state_);
  ASSERT_TRUE(dawn_representation);

  auto scoped_access = dawn_representation->BeginScopedAccess(
      wgpu::TextureUsage::TextureBinding,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  EXPECT_TRUE(scoped_access);
}

// Validates that producing a GL representation of a native D3D12 texture after
// Dawn has used it doesn't affect Dawn's cached SharedTextureMemory.
TEST_P(D3DImageBackingFactoryTest, NativeD3D12TextureDawnAfterGL) {
  if (!context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "This test requires the Graphite-Dawn D3D12 backend";
  }

  wgpu::Device dawn_device =
      context_state_->dawn_context_provider()->GetDevice();
  Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device =
      dawn::native::d3d12::GetD3D12Device(dawn_device.Get());
  ASSERT_TRUE(d3d12_device);

  constexpr gfx::Size size(4, 4);
  Microsoft::WRL::ComPtr<ID3D12Resource> resource;
  ASSERT_HRESULT_SUCCEEDED(CreateD3D12Texture(
      d3d12_device.Get(), size, D3D12_HEAP_FLAG_SHARED, &resource));

  const Mailbox mailbox = Mailbox::Generate();
  auto backing = D3DImageBacking::CreateFromD3D12Texture(
      mailbox,
      SharedImageInfo(
          viz::SinglePlaneFormat::kRGBA_8888, size, gfx::ColorSpace(),
          SHARED_IMAGE_USAGE_VIDEO_DECODE | SHARED_IMAGE_USAGE_GLES2_READ |
              SHARED_IMAGE_USAGE_WEBGPU_READ,
          "NativeD3D12Texture"),
      resource, context_state_->GetGLFormatCaps(), GL_TEXTURE_EXTERNAL_OES,
      /*array_slice=*/0);
  ASSERT_TRUE(backing);
  D3DImageBacking* backing_ptr = backing.get();
  backing->SetCleared();
  auto shared_image_ref = shared_image_manager_.Register(
      std::move(backing), memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  auto begin_dawn_access = [&]() {
    auto dawn_representation =
        shared_image_representation_factory_->ProduceDawn(
            mailbox, dawn_device, wgpu::BackendType::D3D12, {}, context_state_);
    ASSERT_TRUE(dawn_representation);
    auto scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::TextureBinding,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(scoped_access);
  };

  // Populate Dawn's cache before opening the resource on ANGLE.
  begin_dawn_access();
  EXPECT_FALSE(backing_ptr->angle_d3d11_texture_from_d3d12_for_testing());

  // Open the ANGLE texture and perform a GL read.
  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  ASSERT_TRUE(gl_representation);
  EXPECT_TRUE(backing_ptr->angle_d3d11_texture_from_d3d12_for_testing());
  {
    auto scoped_access = gl_representation->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    EXPECT_TRUE(scoped_access);
  }

  // Dawn must still be able to use its cached SharedTextureMemory.
  begin_dawn_access();
}

// Verify a fenced native D3D12 video write is visible to GL and Dawn.
TEST_P(D3DImageBackingFactoryTest, NativeD3D12VideoWriteGLAndDawnRead) {
  if (!context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "This test requires the Graphite-Dawn D3D12 backend";
  }

  // Use Dawn's D3D12 device so the Dawn read imports the resource directly.
  auto* dawn_context_provider = context_state_->dawn_context_provider();
  wgpu::Device dawn_device = dawn_context_provider->GetDevice();
  Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device =
      dawn::native::d3d12::GetD3D12Device(dawn_device.Get());
  ASSERT_TRUE(d3d12_device);

  // Create a shared texture for the video writer and both graphics readers.
  constexpr gfx::Size size(1, 1);
  Microsoft::WRL::ComPtr<ID3D12Resource> resource;
  ASSERT_HRESULT_SUCCEEDED(CreateD3D12Texture(
      d3d12_device.Get(), size, D3D12_HEAP_FLAG_SHARED, &resource));

  const Mailbox mailbox = Mailbox::Generate();
  auto backing = D3DImageBacking::CreateFromD3D12Texture(
      mailbox,
      SharedImageInfo(
          viz::SinglePlaneFormat::kRGBA_8888, size, gfx::ColorSpace(),
          SHARED_IMAGE_USAGE_VIDEO_DECODE | SHARED_IMAGE_USAGE_GLES2_READ |
              SHARED_IMAGE_USAGE_WEBGPU_READ,
          "NativeD3D12VideoWrite"),
      resource, context_state_->GetGLFormatCaps(), GL_TEXTURE_2D,
      /*array_slice=*/0);
  ASSERT_TRUE(backing);
  auto shared_image_ref = shared_image_manager_.Register(
      std::move(backing), memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  // Fill the video output on a direct queue without requiring a decoder.
  D3D12_COMMAND_QUEUE_DESC queue_desc = {.Type =
                                             D3D12_COMMAND_LIST_TYPE_DIRECT};
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
  ASSERT_HRESULT_SUCCEEDED(
      d3d12_device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)));
  Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
  ASSERT_HRESULT_SUCCEEDED(d3d12_device->CreateCommandAllocator(
      queue_desc.Type, IID_PPV_ARGS(&allocator)));
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> command_list;
  ASSERT_HRESULT_SUCCEEDED(
      d3d12_device->CreateCommandList(0, queue_desc.Type, allocator.Get(),
                                      nullptr, IID_PPV_ARGS(&command_list)));

  // Create the render-target view used to fill the simulated video frame.
  D3D12_DESCRIPTOR_HEAP_DESC rtv_heap_desc = {
      .Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV, .NumDescriptors = 1};
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtv_heap;
  ASSERT_HRESULT_SUCCEEDED(d3d12_device->CreateDescriptorHeap(
      &rtv_heap_desc, IID_PPV_ARGS(&rtv_heap)));
  const auto rtv = rtv_heap->GetCPUDescriptorHandleForHeapStart();
  d3d12_device->CreateRenderTargetView(resource.Get(), nullptr, rtv);

  // Record a green frame, then return the resource to its shared COMMON state.
  D3D12_RESOURCE_BARRIER barrier = {};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = resource.Get();
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  command_list->ResourceBarrier(1, &barrier);
  constexpr std::array<float, 4> kGreen = {0, 1, 0, 1};
  command_list->ClearRenderTargetView(rtv, kGreen.data(), 0, nullptr);
  std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
  command_list->ResourceBarrier(1, &barrier);
  ASSERT_HRESULT_SUCCEEDED(command_list->Close());

  auto fence = gfx::D3DSharedFence::CreateForD3D12(queue);
  ASSERT_TRUE(fence);
  auto video_representation = shared_image_manager_.ProduceVideo(
      queue, mailbox, memory_type_tracker_.get());
  ASSERT_TRUE(video_representation);
  {
    // Submit the video write and publish its queue-signaled completion fence.
    auto write_access = video_representation->BeginScopedWriteAccess();
    ASSERT_TRUE(write_access);
    write_access->SetEndAccessFence(fence);
    ID3D12CommandList* command_lists[] = {command_list.Get()};
    queue->ExecuteCommandLists(1, command_lists);
    ASSERT_TRUE(fence->IncrementAndSignalD3D12());
  }
  shared_image_ref->SetCleared();

  {
    // Read the video output through ANGLE and verify the green pixel.
    auto gl_representation =
        shared_image_representation_factory_->ProduceGLTexturePassthrough(
            mailbox);
    ASSERT_TRUE(gl_representation);
    auto read_access = gl_representation->BeginScopedAccess(
        GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
        SharedImageRepresentation::AllowUnclearedAccess::kNo);
    ASSERT_TRUE(read_access);

    gl::GLApi* api = gl::g_current_gl_context;
    GLuint fbo = 0;
    api->glGenFramebuffersEXTFn(1, &fbo);
    SCOPED_GL_CLEANUP_PTR(api, DeleteFramebuffersEXT, 1, fbo);
    api->glBindFramebufferEXTFn(GL_FRAMEBUFFER, fbo);
    api->glFramebufferTexture2DEXTFn(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
        gl_representation->GetTexturePassthrough()->service_id(), 0);
    ASSERT_EQ(api->glCheckFramebufferStatusEXTFn(GL_FRAMEBUFFER),
              static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));
    std::array<uint8_t, 4> pixel = {};
    api->glReadPixelsFn(0, 0, size.width(), size.height(), GL_RGBA,
                        GL_UNSIGNED_BYTE, pixel.data());
    EXPECT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));
    EXPECT_EQ(pixel, (std::array<uint8_t, 4>{0, 255, 0, 255}));
  }

  // Read the same output through Dawn after releasing GL access.
  auto dawn_representation = shared_image_representation_factory_->ProduceDawn(
      mailbox, dawn_device, wgpu::BackendType::D3D12, {}, context_state_);
  ASSERT_TRUE(dawn_representation);
  auto read_access = dawn_representation->BeginScopedAccess(
      wgpu::TextureUsage::CopySrc,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  ASSERT_TRUE(read_access);
  CheckDawnPixels(read_access.get(), dawn_context_provider->GetInstance(),
                  dawn_device, size, {0, 255, 0, 255});
}

TEST_P(D3DImageBackingFactoryTest,
       CreateFromVideoTextureViaFactoryMultiplanar) {
  RunVideoTest(/*use_shared_handle=*/true,
               /*use_factory=*/true);
}

void D3DImageBackingFactoryTest::RunOverlayTest(bool use_shared_handle,
                                                bool use_factory) {
  constexpr gfx::Size size(32, 32);

  constexpr uint8_t kYFillValue = 0x12;
  constexpr uint8_t kUFillValue = 0x23;
  constexpr uint8_t kVFillValue = 0x34;

  auto shared_image_ref =
      CreateVideoImage(size, kYFillValue, kUFillValue, kVFillValue,
                       use_shared_handle, use_factory);
  ASSERT_TRUE(shared_image_ref);

  auto overlay_representation =
      shared_image_representation_factory_->ProduceOverlay(
          shared_image_ref->mailbox());

  auto scoped_read_access = overlay_representation->BeginScopedReadAccess();
  ASSERT_TRUE(scoped_read_access);

  std::optional<gl::DCLayerOverlayImage> overlay_image =
      scoped_read_access->GetDCLayerOverlayImage();
  ASSERT_TRUE(overlay_image);
  EXPECT_EQ(overlay_image->type(), gl::DCLayerOverlayType::kD3D11Texture);

  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      shared_image_factory_->GetDeviceForTesting();

  CD3D11_TEXTURE2D_DESC staging_desc(
      DXGI_FORMAT_NV12, size.width(), size.height(), 1, 1, 0,
      D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);

  Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_texture;
  HRESULT hr =
      d3d11_device->CreateTexture2D(&staging_desc, nullptr, &staging_texture);
  ASSERT_EQ(hr, S_OK);

  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  d3d11_device->GetImmediateContext(&device_context);

  device_context->CopyResource(staging_texture.Get(),
                               overlay_image->d3d11_video_texture());
  D3D11_MAPPED_SUBRESOURCE mapped_resource = {};
  hr = device_context->Map(staging_texture.Get(), 0, D3D11_MAP_READ, 0,
                           &mapped_resource);
  ASSERT_EQ(hr, S_OK);

  CheckNV12(static_cast<const uint8_t*>(mapped_resource.pData),
            mapped_resource.RowPitch, size, kYFillValue, kUFillValue,
            kVFillValue);

  device_context->Unmap(staging_texture.Get(), 0);
}

TEST_P(D3DImageBackingFactoryTest, CreateFromVideoTextureOverlay) {
  // TODO(crbug.com/542565485): Enable once overlay access to a video texture is
  // supported for the Graphite-Dawn D3D12 backend.
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "Overlay access to video is not implemented.";
  }

  RunOverlayTest(/*use_shared_handle=*/false, /*use_factory=*/false);
}

TEST_P(D3DImageBackingFactoryTest, CreateFromVideoTextureSharedHandleOverlay) {
  RunOverlayTest(/*use_shared_handle=*/true, /*use_factory=*/false);
}

TEST_P(D3DImageBackingFactoryTest,
       CreateFromVideoTextureViaFactoryMultiplanarOverlay) {
  RunOverlayTest(/*use_shared_handle=*/true,
                 /*use_factory=*/true);
}

void D3DImageBackingFactoryTest::RunCreateFromSharedMemoryMultiplanarTest(
    bool use_async_copy) {
  constexpr gfx::Size size(32, 32);
  constexpr size_t kDataSize = size.width() * size.height() * 3 / 2;

  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  // This test writes to the created SharedImages via GL and then reads back
  // those contents via GL for verification.
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_VIDEO_DECODE |
      gpu::SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;

  auto shm_region = base::UnsafeSharedMemoryRegion::Create(kDataSize);
  {
    base::WritableSharedMemoryMapping shm_mapping = shm_region.Map();
    FillNV12(shm_mapping.GetMemoryAs<uint8_t>(), size, 255, 255, 255);
  }

  gfx::GpuMemoryBufferHandle shm_gmb_handle(shm_region.Duplicate());
  DCHECK(shm_gmb_handle.region().IsValid());
  shm_gmb_handle.stride = size.width();

  // CompoundImageBacking wrapping D3DImageBacking is required for shared
  // memory support.
  auto backing = CompoundImageBacking::CreateSharedMemoryForTesting(
      shared_image_factory_.get(), copy_manager_, mailbox,
      std::move(shm_gmb_handle),
      SharedImageInfo(viz::MultiPlaneFormat::kNV12, size, gfx::ColorSpace(),
                      kTopLeft_GrSurfaceOrigin, kUnpremul_SkAlphaType, usage,
                      "TestLabel"));
  EXPECT_NE(backing, nullptr);

  EXPECT_EQ(backing->mailbox(), mailbox);
  EXPECT_EQ(backing->size(), size);
  EXPECT_EQ(backing->format(), viz::MultiPlaneFormat::kNV12);
  EXPECT_EQ(backing->color_space(), gfx::ColorSpace());
  EXPECT_EQ(backing->surface_origin(), kTopLeft_GrSurfaceOrigin);
  EXPECT_EQ(backing->alpha_type(), kUnpremul_SkAlphaType);
  EXPECT_EQ(backing->usage(), usage);
  EXPECT_TRUE(backing->IsCleared());

  auto shared_image_ref = shared_image_manager_.Register(
      std::move(backing), memory_type_tracker_.get());

  constexpr uint8_t kYClearValue = 0x12;
  constexpr uint8_t kUClearValue = 0x23;
  constexpr uint8_t kVClearValue = 0x34;

  gl::GLApi* api = gl::g_current_gl_context;

  GLuint fbo;
  api->glGenFramebuffersEXTFn(1, &fbo);
  ASSERT_NE(fbo, 0u);
  SCOPED_GL_CLEANUP_PTR(api, DeleteFramebuffersEXT, 1, fbo);
  api->glBindFramebufferEXTFn(GL_FRAMEBUFFER, fbo);

  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  ASSERT_NE(gl_representation, nullptr);

  auto gl_access = gl_representation->BeginScopedAccess(
      GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  ASSERT_NE(gl_access, nullptr);

  GLuint y_texture_id =
      gl_representation->GetTexturePassthrough(/*plane_index=*/0)->service_id();
  api->glBindTextureFn(GL_TEXTURE_2D, y_texture_id);
  api->glFramebufferTexture2DEXTFn(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D, y_texture_id, 0);
  ASSERT_EQ(api->glCheckFramebufferStatusEXTFn(GL_FRAMEBUFFER),
            static_cast<unsigned>(GL_FRAMEBUFFER_COMPLETE));
  ASSERT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));

  GLubyte y_value;
  api->glReadPixelsFn(size.width() / 2, size.height() / 2, 1, 1, GL_RED,
                      GL_UNSIGNED_BYTE, &y_value);
  EXPECT_EQ(255, y_value);

  api->glViewportFn(0, 0, size.width(), size.height());
  api->glClearColorFn(kYClearValue / 255.0f, 0, 0, 0);
  api->glClearFn(GL_COLOR_BUFFER_BIT);

  api->glReadPixelsFn(size.width() / 2, size.height() / 2, 1, 1, GL_RED,
                      GL_UNSIGNED_BYTE, &y_value);
  EXPECT_EQ(kYClearValue, y_value);

  GLuint uv_texture_id =
      gl_representation->GetTexturePassthrough(/*plane_index=*/1)->service_id();
  api->glBindTextureFn(GL_TEXTURE_2D, uv_texture_id);
  api->glFramebufferTexture2DEXTFn(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D, uv_texture_id, 0);
  ASSERT_EQ(api->glCheckFramebufferStatusEXTFn(GL_FRAMEBUFFER),
            static_cast<unsigned>(GL_FRAMEBUFFER_COMPLETE));
  ASSERT_EQ(api->glGetErrorFn(), static_cast<GLenum>(GL_NO_ERROR));

  GLubyte uv_value[2];
  api->glReadPixelsFn(size.width() / 4, size.height() / 4, 1, 1, GL_RG,
                      GL_UNSIGNED_BYTE, uv_value);
  EXPECT_EQ(255, uv_value[0]);
  EXPECT_EQ(255, uv_value[1]);

  api->glViewportFn(0, 0, size.width(), size.height());
  api->glClearColorFn(kUClearValue / 255.0f, kVClearValue / 255.0f, 0, 0);
  api->glClearFn(GL_COLOR_BUFFER_BIT);

  api->glReadPixelsFn(size.width() / 4, size.height() / 4, 1, 1, GL_RG,
                      GL_UNSIGNED_BYTE, uv_value);
  EXPECT_EQ(kUClearValue, uv_value[0]);
  EXPECT_EQ(kVClearValue, uv_value[1]);

  gl_access.reset();
  gl_representation.reset();

  if (use_async_copy) {
    base::RunLoop run_loop;
    shared_image_ref->CopyToGpuMemoryBufferAsync(
        base::BindLambdaForTesting([&](bool succeeded) {
            EXPECT_TRUE(succeeded);
            run_loop.Quit();
        }));
    run_loop.Run();
  } else {
    EXPECT_TRUE(shared_image_ref->CopyToGpuMemoryBuffer());
  }

  {
    base::WritableSharedMemoryMapping shm_mapping = shm_region.Map();
    CheckNV12(shm_mapping.GetMemoryAs<uint8_t>(), size.width(), size,
              kYClearValue, kUClearValue, kVClearValue);
  }

  {
    auto overlay_representation =
        shared_image_representation_factory_->ProduceOverlay(mailbox);

    auto scoped_read_access = overlay_representation->BeginScopedReadAccess();
    ASSERT_TRUE(scoped_read_access);

    std::optional<gl::DCLayerOverlayImage> overlay_image =
        scoped_read_access->GetDCLayerOverlayImage();
    ASSERT_TRUE(overlay_image);
    EXPECT_EQ(overlay_image->type(), gl::DCLayerOverlayType::kShMemPixmap);

    CheckNV12(overlay_image->shm_video_pixmap().data(),
              overlay_image->pixmap_stride(), size, kYClearValue, kUClearValue,
              kVClearValue);
  }
}

TEST_P(D3DImageBackingFactoryTest, CreateFromSharedMemoryMultiplanar) {
    RunCreateFromSharedMemoryMultiplanarTest(/*use_async_copy=*/false);
}

TEST_P(D3DImageBackingFactoryTest, CreateFromSharedMemoryMultiplanarAsyncCopy) {
    RunCreateFromSharedMemoryMultiplanarTest(/*use_async_copy=*/true);
}

// Verifies that a multi-planar NV12 image can be created without DXGI handle
// for use with software GMBs.
void D3DImageBackingFactoryTest::RunMultiplanarUploadAndReadback() {
  constexpr gfx::Size size(32, 32);
  constexpr size_t kDataSize = size.width() * size.height() * 3 / 2;
  constexpr SkAlphaType alpha_type = kOpaque_SkAlphaType;
  constexpr gfx::ColorSpace color_space;
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_CPU_UPLOAD;
  constexpr auto format = viz::MultiPlaneFormat::kNV12;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  auto owned_backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, alpha_type, usage,
       "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(owned_backing, nullptr);
  SharedImageBacking* backing = owned_backing.get();

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image_ref =
      shared_image_manager_.Register(std::move(owned_backing),
                                     memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  constexpr uint8_t kInitialY = 255;
  constexpr uint8_t kInitialU = 255;
  constexpr uint8_t kInitialV = 0;

  std::vector<uint8_t> buffer(kDataSize);
  FillNV12(buffer.data(), size, kInitialY, kInitialU, kInitialV);

  // Make pixmaps that point to each plane for use with upload/readback.
  std::vector<SkPixmap> pixmaps;
  {
    size_t plane_offset = 0;
    for (int plane = 0; plane < format.NumberOfPlanes(); ++plane) {
      gfx::Size plane_size = format.GetPlaneSize(plane, size);
      auto info = SkImageInfo::Make(gfx::SizeToSkISize(plane_size),
                                    viz::ToClosestSkColorType(format, plane),
                                    alpha_type, color_space.ToSkColorSpace());
      DCHECK_LE(info.computeMinByteSize() + plane_offset, kDataSize);
      pixmaps.emplace_back(info, UNSAFE_TODO(buffer.data() + plane_offset),
                           info.minRowBytes());
      plane_offset += info.computeMinByteSize();
    }
  }

  // Upload initial data into the image.
  backing->UploadFromMemory(pixmaps);
  backing->SetCleared();

  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_TRUE(skia_representation);

  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
      scoped_read_access =
          skia_representation->BeginScopedReadAccess(nullptr, nullptr);
  ASSERT_TRUE(scoped_read_access);

  // Using glReadPixels() to check each plane has expected data after upload
  // doesn't work due to https://anglebug.com/7998. Instead draw from NV12
  // textures into a RGBA texture and readback from the RGBA texture.
  SkImageInfo rgba_image_info =
      SkImageInfo::Make(size.width(), size.height(), kRGBA_8888_SkColorType,
                        alpha_type, color_space.ToSkColorSpace());

  SkBitmap dst_bitmap;
  dst_bitmap.allocPixels(rgba_image_info);
  {
    auto source_image = scoped_read_access->CreateSkImage(context_state_.get());
    ASSERT_TRUE(source_image);

    sk_sp<SkSurface> dest_surface;
    SkSurfaceProps surface_props(0, kUnknown_SkPixelGeometry);
    if (context_state_->gr_context()) {
      dest_surface = SkSurfaces::RenderTarget(
          context_state_->gr_context(), skgpu::Budgeted::kNo, rgba_image_info,
          0, kTopLeft_GrSurfaceOrigin, &surface_props);
    } else {
      DCHECK(context_state_->gpu_main_graphite_recorder());
      dest_surface = SkSurfaces::RenderTarget(
          context_state_->gpu_main_graphite_recorder(), rgba_image_info,
          skgpu::Mipmapped::kNo, &surface_props);
    }
    ASSERT_NE(dest_surface, nullptr);

    {
      auto* canvas = dest_surface->getCanvas();
      SkPaint paint;
      paint.setBlendMode(SkBlendMode::kSrc);

      canvas->drawImageRect(source_image, gfx::RectToSkRect(gfx::Rect(size)),
                            gfx::RectToSkRect(gfx::Rect(size)),
                            SkSamplingOptions(), &paint,
                            SkCanvas::kStrict_SrcRectConstraint);
    }

    sk_sp<SkImage> dst_image;
    if (context_state_->gr_context()) {
      GrBackendTexture backend_texture = SkSurfaces::GetBackendTexture(
          dest_surface.get(), SkSurfaces::BackendHandleAccess::kFlushWrite);
      dst_image = SkImages::BorrowTextureFrom(
          context_state_->gr_context(), backend_texture,
          kTopLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType, alpha_type,
          nullptr);
    } else {
      dst_image = SkSurfaces::AsImage(dest_surface);
    }
    ASSERT_TRUE(dst_image);

    EXPECT_TRUE(ReadPixels(scoped_read_access.get(), dst_image, rgba_image_info,
                           dst_bitmap.getPixels(),
                           rgba_image_info.minRowBytes(), 0, 0));
  }

  // YUV(255, 255, 0) maps to RGB(255, 74, 255).
  SkColor expected_rgba_color = SkColorSetARGB(255, 74, 255, 255);

  SkBitmap expected_bitmap;
  expected_bitmap.allocPixels(rgba_image_info);
  expected_bitmap.eraseColor(expected_rgba_color);

  EXPECT_TRUE(cc::MatchesBitmap(dst_bitmap, expected_bitmap,
                                cc::ExactPixelComparator()));

  // Clear out `buffer` and then readback into it and verify YUV(255, 255, 0)
  // was read back.
  FillNV12(buffer.data(), size, 0, 0, 0);
  ASSERT_TRUE(backing->ReadbackToMemory(pixmaps));
  CheckNV12(buffer.data(), size.width(), size, kInitialY, kInitialU, kInitialV);
}

TEST_P(D3DImageBackingFactoryTest, MultiplanarUploadAndReadback) {
  // TODO(crbug.com/544806581): Enable once CPU upload/readback is supported for
  // the Graphite-Dawn D3D12 backend.
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "CPU upload/readback of a D3D11On12 texture is under "
                    "development";
  }

  RunMultiplanarUploadAndReadback();
}

// Verifies that UploadFromMemory flushes pending Graphite commands. Draws blue
// via Skia, then uploads red pixels. The final result should be red.
TEST_P(D3DImageBackingFactoryTest, UploadAfterSkiaWrite) {
  // TODO(crbug.com/544806581): Enable once CPU upload/readback is supported for
  // the Graphite-Dawn D3D12 backend.
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "CPU upload/readback of a D3D11On12 texture is under "
                    "development";
  }

  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(4, 4);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE |
      SHARED_IMAGE_USAGE_CPU_UPLOAD;
  const auto mailbox = Mailbox::Generate();

  auto owned_backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(owned_backing);
  SharedImageBacking* backing = owned_backing.get();

  auto factory_ref = shared_image_manager_.Register(std::move(owned_backing),
                                                    memory_type_tracker_.get());
  ASSERT_TRUE(factory_ref);

  // Write blue via Skia.
  {
    auto skia_representation =
        shared_image_representation_factory_->ProduceSkia(mailbox,
                                                          context_state_);
    ASSERT_TRUE(skia_representation);

    auto scoped_write_access = skia_representation->BeginScopedWriteAccess(
        /*begin_semaphores=*/nullptr, /*end_semaphores=*/nullptr,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_write_access);

    SkCanvas* canvas = scoped_write_access->surface()->getCanvas();
    canvas->clear(SkColors::kBlue);
    context_state_->FlushWriteAccess(scoped_write_access.get());
    skia_representation->SetCleared();
  }

  // Upload red pixels. This should flush any pending Graphite commands first,
  // then overwrite the texture with red.
  const size_t num_pixels = size.width() * size.height();
  std::vector<uint8_t> red_pixels(num_pixels * 4);
  for (size_t i = 0; i < num_pixels; i++) {
    red_pixels[i * 4 + 0] = 255;
    red_pixels[i * 4 + 1] = 0;
    red_pixels[i * 4 + 2] = 0;
    red_pixels[i * 4 + 3] = 255;
  }
  auto info = SkImageInfo::Make(size.width(), size.height(),
                                kRGBA_8888_SkColorType, kPremul_SkAlphaType,
                                color_space.ToSkColorSpace());
  std::vector<SkPixmap> pixmaps = {
      SkPixmap(info, red_pixels.data(), info.minRowBytes())};
  ASSERT_TRUE(backing->UploadFromMemory(pixmaps));

  // Verify the final color is red.
  CheckSkiaPixels(mailbox, size, {255, 0, 0, 255});
}

// Verifies that ReadbackToMemory flushes pending Graphite commands. Draws blue
// via Skia, then reads back. The result should be blue.
TEST_P(D3DImageBackingFactoryTest, ReadbackAfterSkiaWrite) {
  // TODO(crbug.com/544806581): Enable once CPU upload/readback is supported for
  // the Graphite-Dawn D3D12 backend.
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "CPU upload/readback of a D3D11On12 texture is under "
                    "development";
  }

  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(4, 4);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE |
      SHARED_IMAGE_USAGE_CPU_READ;
  const auto mailbox = Mailbox::Generate();

  auto owned_backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(owned_backing);
  SharedImageBacking* backing = owned_backing.get();

  auto factory_ref = shared_image_manager_.Register(std::move(owned_backing),
                                                    memory_type_tracker_.get());
  ASSERT_TRUE(factory_ref);

  // Write blue via Skia.
  {
    auto skia_representation =
        shared_image_representation_factory_->ProduceSkia(mailbox,
                                                          context_state_);
    ASSERT_TRUE(skia_representation);

    auto scoped_write_access = skia_representation->BeginScopedWriteAccess(
        /*begin_semaphores=*/nullptr, /*end_semaphores=*/nullptr,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_write_access);

    SkCanvas* canvas = scoped_write_access->surface()->getCanvas();
    canvas->clear(SkColors::kBlue);
    context_state_->FlushWriteAccess(scoped_write_access.get());
    skia_representation->SetCleared();
  }

  // Read back pixels. This should flush any pending Graphite commands first,
  // then read the correct blue data from the texture.
  const size_t num_pixels = size.width() * size.height();
  std::vector<uint8_t> readback_pixels(num_pixels * 4, 0);
  auto info = SkImageInfo::Make(size.width(), size.height(),
                                kRGBA_8888_SkColorType, kPremul_SkAlphaType,
                                color_space.ToSkColorSpace());
  std::vector<SkPixmap> pixmaps = {
      SkPixmap(info, readback_pixels.data(), info.minRowBytes())};
  ASSERT_TRUE(backing->ReadbackToMemory(pixmaps));

  // Verify every pixel is blue (RGBA: 0, 0, 255, 255).
  constexpr auto kExpectedColor =
      std::to_array<uint8_t>({0, 0, 255, 255});  // Blue
  for (size_t i = 0; i < num_pixels; ++i) {
    for (size_t j = 0; j < 4; ++j) {
      ASSERT_EQ(readback_pixels[i * 4 + j], kExpectedColor[j])
          << "Mismatch at pixel " << i << " component " << j;
    }
  }
}

TEST_P(D3DImageBackingFactoryTest, CanCreateScanoutBacking) {
  const gfx::Size arbitrary_size = gfx::Size(4, 4);

  // E.g. a hardware decoded video frame
  EXPECT_TRUE(shared_image_factory_->CanCreateSharedImage(
      gpu::SHARED_IMAGE_USAGE_VIDEO_DECODE | gpu::SHARED_IMAGE_USAGE_SCANOUT,
      viz::MultiPlaneFormat::kNV12, arbitrary_size, /*thread_safe=*/false,
      gfx::GpuMemoryBufferType::DXGI_SHARED_HANDLE, GrContextType ::kGL, {}));

  // E.g. getDisplayMedia content, like a shared window
  EXPECT_TRUE(shared_image_factory_->CanCreateSharedImage(
      gpu::SHARED_IMAGE_USAGE_SCANOUT, viz::MultiPlaneFormat::kNV12,
      arbitrary_size, /*thread_safe=*/false,
      gfx::GpuMemoryBufferType::DXGI_SHARED_HANDLE, GrContextType ::kGL, {}));

  // E.g. delegated compositing draw quad resources
  EXPECT_EQ(
      gl::DirectCompositionTextureSupported(),
      shared_image_factory_->CanCreateSharedImage(
          gpu::SHARED_IMAGE_USAGE_SCANOUT, viz::SinglePlaneFormat::kBGRA_8888,
          arbitrary_size, /*thread_safe=*/false,
          gfx::GpuMemoryBufferType::EMPTY_BUFFER, GrContextType ::kGL, {}));
}

TEST_P(D3DImageBackingFactoryTest, CreateP010Backing) {
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "The factory has no D3D11 device to create textures with.";
  }

  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      gl::QueryD3D11DeviceObjectFromANGLE();
  ASSERT_TRUE(d3d11_device);

  constexpr UINT kRequiredUsage = D3D11_FORMAT_SUPPORT_TEXTURE2D |
                                  D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
                                  D3D11_FORMAT_SUPPORT_RENDER_TARGET;
  UINT format_support = 0;
  if (FAILED(d3d11_device->CheckFormatSupport(DXGI_FORMAT_P010,
                                              &format_support)) ||
      (format_support & kRequiredUsage) != kRequiredUsage) {
    GTEST_SKIP() << "D3D device does not support P010";
  }

  constexpr gfx::Size size(32, 32);
  constexpr auto format = viz::MultiPlaneFormat::kP010;
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_CPU_UPLOAD;

  EXPECT_TRUE(shared_image_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false,
      gfx::GpuMemoryBufferType::EMPTY_BUFFER, context_state_->gr_context_type(),
      {}));

  auto backing = shared_image_factory_->CreateSharedImage(
      gpu::Mailbox::Generate(),
      {format, size, gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
       kUnpremul_SkAlphaType, usage, "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);
  EXPECT_EQ(backing->format(), format);
  EXPECT_EQ(backing->size(), size);
}

// Dawn can't import packed YUV textures, so the backing must not hand them to
// Dawn. A failed import loses the Dawn device, and with it the Graphite
// context.
void D3DImageBackingFactoryTest::RunPackedYuvNotImportedToDawnTest(
    viz::SharedImageFormat format) {
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "The factory has no D3D11 device to create textures with.";
  }

  constexpr gfx::Size size(32, 32);
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
  if (!shared_image_factory_->CanCreateSharedImage(
          usage, format, size, /*thread_safe=*/false,
          gfx::GpuMemoryBufferType::EMPTY_BUFFER,
          context_state_->gr_context_type(), {})) {
    GTEST_SKIP() << "D3D device can't sample " << format.ToString()
                 << " through its aliased view";
  }

  const auto mailbox = Mailbox::Generate();
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, gfx::ColorSpace::CreateREC709(), kTopLeft_GrSurfaceOrigin,
       kOpaque_SkAlphaType, usage, "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  if (context_state_->gr_context()) {
    // Ganesh samples the texture through its GL representation.
    EXPECT_TRUE(skia_representation);
    return;
  }

  // Graphite reads through Dawn.
  EXPECT_FALSE(skia_representation);
  wgpu::Device device = context_state_->dawn_context_provider()->GetDevice();
  wgpu::AdapterInfo adapter_info;
  device.GetAdapter().GetInfo(&adapter_info);
  EXPECT_FALSE(shared_image_representation_factory_->ProduceDawn(
      mailbox, device, adapter_info.backendType, {}, context_state_));
  EXPECT_FALSE(context_state_->dawn_context_provider()->GetResetStatus());
}

TEST_P(D3DImageBackingFactoryTest, Y210NotImportedToDawn) {
  RunPackedYuvNotImportedToDawnTest(viz::SinglePlaneFormat::kY210);
}

TEST_P(D3DImageBackingFactoryTest, Y210UnsupportedUsages) {
  auto can_create = [&](gpu::SharedImageUsageSet usage, const gfx::Size& size) {
    return shared_image_factory_->CanCreateSharedImage(
        usage, viz::SinglePlaneFormat::kY210, size, /*thread_safe=*/false,
        gfx::GpuMemoryBufferType::EMPTY_BUFFER,
        context_state_->gr_context_type(), {});
  };
  constexpr gfx::Size size(32, 32);
  if (!can_create(gpu::SHARED_IMAGE_USAGE_DISPLAY_READ, size)) {
    GTEST_SKIP() << "D3D device can't sample Y210 through its aliased view";
  }

  for (gpu::SharedImageUsageSet usage :
       {gpu::SHARED_IMAGE_USAGE_GLES2_WRITE,
        gpu::SHARED_IMAGE_USAGE_RASTER_WRITE,
        gpu::SHARED_IMAGE_USAGE_DISPLAY_WRITE,
        gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE,
        gpu::SHARED_IMAGE_USAGE_WEBGPU_READ,
        gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE}) {
    EXPECT_FALSE(can_create(gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | usage, size))
        << CreateLabelForSharedImageUsage(usage);
  }
  EXPECT_FALSE(can_create(gpu::SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER |
                              gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
                              gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE,
                          gfx::Size(64, 1)));
}

TEST_P(D3DImageBackingFactoryTest, Y210CreateSkImage) {
  if (!context_state_->gr_context()) {
    GTEST_SKIP() << "Graphite can't sample Y210 yet";
  }
  constexpr viz::SharedImageFormat format = viz::SinglePlaneFormat::kY210;
  constexpr gfx::Size size(32, 32);
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
  if (!shared_image_factory_->CanCreateSharedImage(
          usage, format, size, /*thread_safe=*/false,
          gfx::GpuMemoryBufferType::EMPTY_BUFFER,
          context_state_->gr_context_type(), {})) {
    GTEST_SKIP() << "D3D device can't sample Y210 through its aliased view";
  }

  // Different Y in even and odd pixels and extreme U and V, so that swapped
  // channels show.
  constexpr uint16_t kY0 = 1023 << 6;
  constexpr uint16_t kY1 = 64 << 6;
  constexpr uint16_t kU = 1023 << 6;
  constexpr uint16_t kV = 0;
  std::vector<uint16_t> pixels;
  for (int i = 0; i < size.GetArea() / 2; ++i) {
    pixels.insert(pixels.end(), {kY0, kU, kY1, kV});
  }
  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = static_cast<UINT>(size.width() * 4);
  CD3D11_TEXTURE2D_DESC desc(DXGI_FORMAT_Y210, size.width(), size.height(), 1,
                             1, D3D11_BIND_SHADER_RESOURCE);
  Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
  ASSERT_HRESULT_SUCCEEDED(
      shared_image_factory_->GetDeviceForTesting()->CreateTexture2D(
          &desc, &data, &d3d11_texture));

  const auto mailbox = Mailbox::Generate();
  auto backing = D3DImageBacking::Create(
      mailbox,
      SharedImageInfo(format, size, gfx::ColorSpace(), kTopLeft_GrSurfaceOrigin,
                      kOpaque_SkAlphaType, usage, "TestLabel"),
      d3d11_texture, /*dxgi_shared_handle_state=*/nullptr,
      context_state_->GetGLFormatCaps(), GL_TEXTURE_2D, /*array_slice=*/0);
  ASSERT_TRUE(backing);
  backing->SetCleared();
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  auto skia_representation = shared_image_representation_factory_->ProduceSkia(
      mailbox, context_state_);
  ASSERT_TRUE(skia_representation);
  auto scoped_read_access =
      skia_representation->BeginScopedReadAccess(nullptr, nullptr);
  ASSERT_TRUE(scoped_read_access);
  sk_sp<SkImage> sk_image =
      scoped_read_access->CreateSkImage(context_state_.get());
  ASSERT_TRUE(sk_image);
  EXPECT_EQ(sk_image->dimensions(), gfx::SizeToSkISize(size));

  SkBitmap bitmap;
  bitmap.allocPixels(SkImageInfo::Make(
      gfx::SizeToSkISize(size), kRGBA_8888_SkColorType, kOpaque_SkAlphaType));
  ASSERT_TRUE(ReadPixels(scoped_read_access.get(), sk_image, bitmap.info(),
                         bitmap.getPixels(), bitmap.rowBytes(), 0, 0));

  // YUV(1023, 1023, 0) and YUV(64, 1023, 0) with the default BT.601 matrix.
  SkBitmap expected_bitmap;
  expected_bitmap.allocPixels(bitmap.info());
  for (int x = 0; x < size.width(); ++x) {
    expected_bitmap.erase(
        x % 2 == 0 ? SkColorSetRGB(74, 255, 255) : SkColorSetRGB(0, 54, 255),
        SkIRect::MakeXYWH(x, 0, 1, size.height()));
  }
  EXPECT_TRUE(cc::MatchesBitmap(bitmap, expected_bitmap,
                                cc::FuzzyPixelComparator()
                                    .SetErrorPixelsPercentageLimit(100.f)
                                    .SetAbsErrorLimit(2)));
}

TEST_P(D3DImageBackingFactoryTest, CanProduceDCompTextureOverlay) {
  if (!gl::DirectCompositionTextureSupported()) {
    GTEST_SKIP() << "IDCompositionTexture not supported";
  }

  constexpr gfx::Size size(32, 32);
  constexpr SkAlphaType alpha_type = kPremul_SkAlphaType;
  constexpr gfx::ColorSpace color_space;
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;
  constexpr auto format = viz::SinglePlaneFormat::kBGRA_8888;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  auto owned_backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, alpha_type, usage,
       "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(owned_backing, nullptr);
  SharedImageBacking* backing = owned_backing.get();

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image_ref =
      shared_image_manager_.Register(std::move(owned_backing),
                                     memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  // Mark it as initialized-- we won't be reading the actual pixels.
  backing->SetCleared();

  auto overlay_representation =
      shared_image_representation_factory_->ProduceOverlay(mailbox);

  auto scoped_read_access = overlay_representation->BeginScopedReadAccess();
  ASSERT_TRUE(scoped_read_access) << "Can begin overlay read access";
  auto overlay_image = scoped_read_access->GetDCLayerOverlayImage();
  ASSERT_TRUE(overlay_image);
  ASSERT_TRUE(overlay_image->dcomp_visual_content())
      << "Overlay image is visual content";
  Microsoft::WRL::ComPtr<IUnknown> visual_content =
      overlay_image->dcomp_visual_content();
  Microsoft::WRL::ComPtr<IDCompositionTexture> dcomp_texture;
  ASSERT_HRESULT_SUCCEEDED(visual_content.As(&dcomp_texture))
      << "Overlay image visual content is a DComp texture";
  ASSERT_TRUE(dcomp_texture);
}

TEST_P(D3DImageBackingFactoryTest, CanProduceVideoForExternalDevice) {
  constexpr gfx::Size size(32, 32);
  constexpr SkAlphaType alpha_type = kPremul_SkAlphaType;
  constexpr gfx::ColorSpace color_space;
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
  constexpr auto format = viz::SinglePlaneFormat::kBGRA_8888;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  auto owned_backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, alpha_type, usage,
       "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(owned_backing, nullptr);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image_ref =
      shared_image_manager_.Register(std::move(owned_backing),
                                     memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);
  shared_image_ref->SetCleared();

  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device;
  UINT creation_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  static const D3D_FEATURE_LEVEL feature_levels[] = {
      D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
      D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3,  D3D_FEATURE_LEVEL_9_2,
      D3D_FEATURE_LEVEL_9_1};
  HRESULT hr =
      D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, 0, creation_flags,
                        feature_levels, std::size(feature_levels),
                        D3D11_SDK_VERSION, &d3d11_device, nullptr, nullptr);
  if (FAILED(hr)) {
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, 0, creation_flags,
                           feature_levels, std::size(feature_levels),
                           D3D11_SDK_VERSION, &d3d11_device, nullptr, nullptr);
  }
  if (FAILED(hr)) {
    GTEST_SKIP()
        << " cannot produce a d3d video representation on this platform";
  }

  auto representation = shared_image_manager_.ProduceVideo(
      d3d11_device, mailbox, memory_type_tracker_.get());
  EXPECT_NE(representation, nullptr);
  auto read_access = representation->BeginScopedReadAccess();
  D3D11TextureAndArrayIndex input_texture = read_access->GetD3D11Texture();
  EXPECT_NE(input_texture.texture, nullptr);
  EXPECT_EQ(input_texture.array_index, 0u);
}

TEST_P(D3DImageBackingFactoryTest,
       ProduceVideoForExternalDeviceReadsUpdatedPixels) {
  // TODO(crbug.com/544806581): Enable once CPU upload/readback is supported for
  // the Graphite-Dawn D3D12 backend.
  if (context_state_->IsGraphiteDawnD3D12()) {
    GTEST_SKIP() << "CPU upload/readback of a D3D11On12 texture is under "
                    "development";
  }

  constexpr gfx::Size size(4, 4);
  constexpr SkAlphaType alpha_type = kPremul_SkAlphaType;
  constexpr gfx::ColorSpace color_space;
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_RASTER_WRITE |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_CPU_UPLOAD;
  constexpr auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  auto owned_backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, alpha_type, usage,
       "TestLabel"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(owned_backing, nullptr);

  SharedImageBacking* backing_ptr = owned_backing.get();
  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image_ref =
      shared_image_manager_.Register(std::move(owned_backing),
                                     memory_type_tracker_.get());
  ASSERT_TRUE(shared_image_ref);

  // Create an external D3D11 device on the same adapter.
  Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
  ASSERT_HRESULT_SUCCEEDED(context_state_->GetD3D11Device().As(&dxgi_device));
  Microsoft::WRL::ComPtr<IDXGIAdapter> dxgi_adapter;
  ASSERT_HRESULT_SUCCEEDED(dxgi_device->GetAdapter(&dxgi_adapter));

  Microsoft::WRL::ComPtr<ID3D11Device> external_d3d11_device;
  UINT creation_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  static const D3D_FEATURE_LEVEL feature_levels[] = {D3D_FEATURE_LEVEL_11_1,
                                                     D3D_FEATURE_LEVEL_11_0};
  HRESULT hr = D3D11CreateDevice(dxgi_adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, 0,
                                 creation_flags, feature_levels,
                                 std::size(feature_levels), D3D11_SDK_VERSION,
                                 &external_d3d11_device, nullptr, nullptr);
  if (FAILED(hr)) {
    GTEST_SKIP()
        << " cannot produce a d3d video representation on this platform";
  }

  // Call ProduceVideo() before the backing has been populated with green
  // pixels.
  auto representation = shared_image_manager_.ProduceVideo(
      external_d3d11_device, mailbox, memory_type_tracker_.get());
  ASSERT_NE(representation, nullptr);

  // Upload solid green (RGBA = {0, 255, 0, 255}) to the backing before
  // BeginScopedReadAccess().
  std::vector<uint8_t> green_pixels(size.width() * size.height() * 4);
  for (size_t i = 0; i < green_pixels.size(); i += 4) {
    green_pixels[i + 0] = 0;
    green_pixels[i + 1] = 255;
    green_pixels[i + 2] = 0;
    green_pixels[i + 3] = 255;
  }
  SkImageInfo info =
      SkImageInfo::Make(size.width(), size.height(), kRGBA_8888_SkColorType,
                        alpha_type, color_space.ToSkColorSpace());
  SkPixmap pixmap(info, green_pixels.data(), info.minRowBytes());
  ASSERT_TRUE(backing_ptr->UploadFromMemory({pixmap}));
  shared_image_ref->SetCleared();

  auto read_access = representation->BeginScopedReadAccess();
  ASSERT_NE(read_access, nullptr);
  D3D11TextureAndArrayIndex input_texture = read_access->GetD3D11Texture();
  ASSERT_NE(input_texture.texture, nullptr);
  EXPECT_EQ(input_texture.array_index, 0u);

  // Read back from `input_texture.texture` on `external_d3d11_device`.
  D3D11_TEXTURE2D_DESC staging_desc = {};
  input_texture.texture->GetDesc(&staging_desc);
  staging_desc.Usage = D3D11_USAGE_STAGING;
  staging_desc.BindFlags = 0;
  staging_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  staging_desc.MiscFlags = 0;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_texture;
  ASSERT_HRESULT_SUCCEEDED(external_d3d11_device->CreateTexture2D(
      &staging_desc, nullptr, &staging_texture));

  Microsoft::WRL::ComPtr<IDXGIKeyedMutex> keyed_mutex;
  ASSERT_HRESULT_SUCCEEDED(input_texture.texture.As(&keyed_mutex));
  ASSERT_HRESULT_SUCCEEDED(keyed_mutex->AcquireSync(0, INFINITE));

  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  external_d3d11_device->GetImmediateContext(&device_context);
  device_context->CopySubresourceRegion(staging_texture.Get(), 0, 0, 0, 0,
                                        input_texture.texture.Get(),
                                        input_texture.array_index, nullptr);
  keyed_mutex->ReleaseSync(0);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  ASSERT_HRESULT_SUCCEEDED(device_context->Map(staging_texture.Get(), 0,
                                               D3D11_MAP_READ, 0, &mapped));
  // SAFETY: `mapped.pData` points to at least 4 bytes for the first RGBA8
  // pixel.
  auto first_pixel =
      UNSAFE_BUFFERS(base::span(static_cast<const uint8_t*>(mapped.pData), 4u));
  const std::array<uint8_t, 4> expected_green = {0, 255, 0, 255};
  EXPECT_EQ(first_pixel, base::span(expected_green));
  device_context->Unmap(staging_texture.Get(), 0);
}

// Verifies that ProduceGLTexturePassthrough() flushes any deferred Graphite
// write so the underlying D3D11 texture is initialized even if a GLES2
// passthrough client reads it without calling BeginScopedAccess().
TEST_P(D3DImageBackingFactoryTest,
       ProduceGLTexturePassthroughFlushesDeferredGraphiteWrite) {
  if (!context_state_->IsGraphiteDawnD3D11()) {
    GTEST_SKIP();
  }

  const auto mailbox = Mailbox::Generate();
  const auto format = viz::SinglePlaneFormat::kRGBA_8888;
  const gfx::Size size(16, 16);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const auto usage = SHARED_IMAGE_USAGE_RASTER_WRITE |
                     SHARED_IMAGE_USAGE_GLES2_READ |
                     SHARED_IMAGE_USAGE_GLES2_WRITE;

  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestDeferredGraphiteGLProduce"},
      kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_NE(backing, nullptr);

  auto factory_ref = shared_image_manager_.Register(std::move(backing),
                                                    memory_type_tracker_.get());

  // Record a Graphite clear to green without forcing a synchronous submit.
  {
    auto skia_representation =
        shared_image_representation_factory_->ProduceSkia(mailbox,
                                                          context_state_);
    ASSERT_NE(skia_representation, nullptr);

    auto scoped_write_access = skia_representation->BeginScopedWriteAccess(
        /*begin_semaphores=*/nullptr, /*end_semaphores=*/nullptr,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_write_access);

    scoped_write_access->surface()->getCanvas()->clear(SkColors::kGreen);
    context_state_->FlushWriteAccess(scoped_write_access.get());
    EXPECT_FALSE(scoped_write_access->NeedGraphiteContextSubmit());
    context_state_->SubmitIfNecessary(
        /*signal_semaphores=*/{},
        scoped_write_access->NeedGraphiteContextSubmit());
    skia_representation->SetCleared();
  }

  // Produce the GL texture passthrough representation and read it back in GL
  // without calling BeginScopedAccess().
  auto gl_representation =
      shared_image_representation_factory_->ProduceGLTexturePassthrough(
          mailbox);
  ASSERT_NE(gl_representation, nullptr);

  GLuint fbo = 0;
  glGenFramebuffersEXT(1, &fbo);
  glBindFramebufferEXT(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2DEXT(
      GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
      gl_representation->GetTexturePassthrough()->service_id(), 0);
  ASSERT_EQ(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER),
            static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));

  std::vector<uint8_t> pixels(size.width() * size.height() * 4, 0);
  glReadPixels(0, 0, size.width(), size.height(), GL_RGBA, GL_UNSIGNED_BYTE,
               pixels.data());
  EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));

  for (size_t i = 0; i < pixels.size(); i += 4) {
    EXPECT_EQ(pixels[i + 0], 0u);
    EXPECT_EQ(pixels[i + 1], 255u);
    EXPECT_EQ(pixels[i + 2], 0u);
    EXPECT_EQ(pixels[i + 3], 255u);
  }

  glBindFramebufferEXT(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffersEXT(1, &fbo);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    D3DImageBackingFactoryTest,
    ::testing::Values(std::make_pair(GrContextType::kGL,
                                     SkiaBackendType::kUnknown),
                      std::make_pair(GrContextType::kGraphiteDawn,
                                     SkiaBackendType::kGraphiteDawnD3D11),
                      std::make_pair(GrContextType::kGraphiteDawn,
                                     SkiaBackendType::kGraphiteDawnD3D12)),
    [](const testing::TestParamInfo<std::pair<GrContextType, SkiaBackendType>>&
           info) {
      switch (info.param.first) {
        case GrContextType::kGL:
          return "GaneshGL";
        case GrContextType::kGraphiteDawn:
          switch (info.param.second) {
            case SkiaBackendType::kGraphiteDawnD3D11:
              return "GraphiteDawnD3D11";
            case SkiaBackendType::kGraphiteDawnD3D12:
              return "GraphiteDawnD3D12";
            default:
              NOTREACHED();
          }
        default:
          NOTREACHED();
      }
    });

class D3DImageBackingFactoryBufferTest : public D3DImageBackingFactoryTestBase {
 public:
  void SetUp() override {
    D3DImageBackingFactoryTestBase::SetUp();
    Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
        gl::QueryD3D11DeviceObjectFromANGLE();
    ASSERT_TRUE(d3d11_device);
    shared_image_factory_ = std::make_unique<D3DImageBackingFactory>(
        d3d11_device, shared_image_manager_.dxgi_shared_handle_manager(),
        GLFormatCaps());
  }

 protected:
  static constexpr wgpu::FeatureName kRequiredFeatures[] = {
      // Required for Dawn interop.
      wgpu::FeatureName::SharedFenceDXGISharedHandle,
      wgpu::FeatureName::SharedBufferMemoryD3D12Resource,
      wgpu::FeatureName::SharedTextureMemoryD3D12Resource,
  };

  void CheckDawnBuffer(wgpu::Buffer src_buffer,
                       const wgpu::Instance& instance,
                       const wgpu::Device& device,
                       const uint32_t size,
                       const uint32_t expected_value) const {
    wgpu::BufferDescriptor buffer_desc{
        .usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead,
        .size = size};
    wgpu::Buffer dst_buffer = device.CreateBuffer(&buffer_desc);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    encoder.CopyBufferToBuffer(src_buffer, 0, dst_buffer, 0, size);
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);

    wgpu::FutureWaitInfo wait_info{
        dst_buffer.MapAsync(wgpu::MapMode::Read, 0, buffer_desc.size,
                            wgpu::CallbackMode::WaitAnyOnly,
                            [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
                              ASSERT_EQ(status, wgpu::MapAsyncStatus::Success);
                            })};
    wgpu::WaitStatus status =
        instance.WaitAny(1, &wait_info, std::numeric_limits<uint64_t>::max());
    EXPECT_EQ(status, wgpu::WaitStatus::Success);

    const uint32_t* dst_value =
        reinterpret_cast<const uint32_t*>(dst_buffer.GetConstMappedRange());

    EXPECT_EQ(expected_value, *dst_value);
  }

  std::unique_ptr<D3DImageBackingFactory> shared_image_factory_;
};

// Verifies that creating a shared image backed by a D3D12 buffer works and can
// be imported into Dawn.
TEST_F(D3DImageBackingFactoryBufferTest, CreateSharedImageImportToDawn) {
  static constexpr auto kTimedWaitAny = wgpu::InstanceFeatureName::TimedWaitAny;
  wgpu::InstanceDescriptor instance_desc = {
      .requiredFeatureCount = 1,
      .requiredFeatures = &kTimedWaitAny,
  };
  dawn::native::Instance instance(&instance_desc);
  wgpu::RequestAdapterOptions adapter_options;
  adapter_options.backendType = wgpu::BackendType::D3D12;

  // allow_unsafe_apis is required to use Dawn's SharedBufferMemory feature.
  std::array<const char*, 1> adapter_enabled_toggles;
  adapter_enabled_toggles[0] = "allow_unsafe_apis";

  wgpu::DawnTogglesDescriptor adapter_toggles_desc;
  adapter_toggles_desc.enabledToggles = adapter_enabled_toggles.data();
  adapter_toggles_desc.enabledToggleCount = adapter_enabled_toggles.size();
  adapter_options.nextInChain = &adapter_toggles_desc;

  std::vector<dawn::native::Adapter> adapters =
      instance.EnumerateAdapters(&adapter_options);
  ASSERT_GT(adapters.size(), 0u);

  wgpu::DeviceDescriptor device_descriptor;
  device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
  device_descriptor.requiredFeatures = kRequiredFeatures;

  wgpu::Device device =
      wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));

  constexpr uint32_t kBufferSize = 4;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();
  auto backing = shared_image_factory_->CreateSharedImage(
      mailbox,
      {viz::SharedImageFormat(), gfx::Size(kBufferSize, 1), gfx::ColorSpace(),
       kTopLeft_GrSurfaceOrigin, kUnknown_SkAlphaType,
       gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
           gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE |
           gpu::SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER,
       "TestLabel"},
      gpu::kNullSurfaceHandle, false);

  // Register the backing and create a wgpu::Buffer from it.
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      shared_image_manager_.Register(std::move(backing),
                                     memory_type_tracker_.get());

  auto dawn_representation =
      shared_image_representation_factory_->ProduceDawnBuffer(
          mailbox, device, wgpu::BackendType::D3D12, /*context_state=*/nullptr);
  ASSERT_NE(dawn_representation, nullptr);

  auto scoped_access = dawn_representation->BeginScopedAccess(
      wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst);
  ASSERT_TRUE(scoped_access);

  wgpu::Buffer buffer(scoped_access->buffer());

  // Create and upload data to a mappable buffer.
  wgpu::BufferDescriptor buffer_desc{
      .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::MapWrite,
      .size = kBufferSize,
      .mappedAtCreation = true};
  wgpu::Buffer src_buffer = device.CreateBuffer(&buffer_desc);

  constexpr uint32_t kBufferData = 0x12345678;
  uint32_t* mapped_range = static_cast<uint32_t*>(src_buffer.GetMappedRange());
  UNSAFE_TODO(std::memcpy(mapped_range, &kBufferData, kBufferSize));
  src_buffer.Unmap();

  // Copy data from the mappable buffer to the imported buffer.
  wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
  encoder.CopyBufferToBuffer(src_buffer, 0, buffer, 0, kBufferSize);
  wgpu::CommandBuffer commands = encoder.Finish();

  wgpu::Queue queue = device.GetQueue();
  queue.Submit(1, &commands);

  // Check that the contents of the imported D3D12 resource within Dawn.
  CheckDawnBuffer(buffer, instance.Get(), device, kBufferSize, kBufferData);

  factory_ref.reset();
}

TEST_F(D3DImageBackingFactoryBufferTest,
       ThreadSafeOnlySupportedForSharedBuffer) {
  const SharedImageUsageSet texture_usage =
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE;
  EXPECT_TRUE(shared_image_factory_->CanCreateSharedImage(
      texture_usage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(64, 64),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));
  // Regular D3D11 2D textures do not support thread_safe.
  EXPECT_FALSE(shared_image_factory_->CanCreateSharedImage(
      texture_usage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(64, 64),
      /*thread_safe=*/true, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));
  // GMB-backed D3D11 textures do not support thread_safe.
  EXPECT_FALSE(shared_image_factory_->CanCreateSharedImage(
      texture_usage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(64, 64),
      /*thread_safe=*/true, gfx::DXGI_SHARED_HANDLE, GrContextType::kGL,
      /*pixel_data=*/{}));

  // DXGI swap chains (CONCURRENT_READ_WRITE) do not support thread_safe.
  const SharedImageUsageSet swapchain_usage =
      texture_usage | SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE;
  EXPECT_FALSE(shared_image_factory_->CanCreateSharedImage(
      swapchain_usage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(64, 64),
      /*thread_safe=*/true, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // D3D12 shared buffers (WEBGPU_SHARED_BUFFER with EMPTY_BUFFER) support
  // thread_safe.
  const SharedImageUsageSet buffer_usage =
      SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER | SHARED_IMAGE_USAGE_WEBGPU_READ |
      SHARED_IMAGE_USAGE_WEBGPU_WRITE;
  EXPECT_TRUE(shared_image_factory_->CanCreateSharedImage(
      buffer_usage, viz::SharedImageFormat(), gfx::Size(4, 1),
      /*thread_safe=*/true, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));
  // Shared buffers cannot be backed by a GMB handle or swap chain.
  EXPECT_FALSE(shared_image_factory_->CanCreateSharedImage(
      buffer_usage, viz::SharedImageFormat(), gfx::Size(4, 1),
      /*thread_safe=*/true, gfx::DXGI_SHARED_HANDLE, GrContextType::kGL,
      /*pixel_data=*/{}));
  EXPECT_FALSE(shared_image_factory_->CanCreateSharedImage(
      buffer_usage | SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE,
      viz::SharedImageFormat(), gfx::Size(4, 1), /*thread_safe=*/true,
      gfx::EMPTY_BUFFER, GrContextType::kGL, /*pixel_data=*/{}));

  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      gl::QueryD3D11DeviceObjectFromANGLE();
  ASSERT_TRUE(d3d11_device);
  D3DImageBackingFactory webnn_only_factory(
      d3d11_device, shared_image_manager_.dxgi_shared_handle_manager(),
      GLFormatCaps(), GpuDriverBugWorkarounds(),
      /*enable_webnn_only_d3d_factory=*/true);
  // Non-buffer-backed WebNN tensor usage is rejected.
  EXPECT_FALSE(webnn_only_factory.CanCreateSharedImage(
      SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR, viz::SinglePlaneFormat::kR_F16,
      gfx::Size(4, 4), /*thread_safe=*/true, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));
  // Buffer-backed WebNN tensors use D3D12 shared buffers and support
  // thread_safe.
  EXPECT_TRUE(webnn_only_factory.CanCreateSharedImage(
      buffer_usage | SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR,
      viz::SinglePlaneFormat::kR_F16, gfx::Size(4, 4), /*thread_safe=*/true,
      gfx::EMPTY_BUFFER, GrContextType::kGL, /*pixel_data=*/{}));
}

// Verifies that a WebNN-only D3D factory restricts support to WebNN shared
// tensors and that buffer support validates GMB type, pixel data, and devices.
TEST_F(D3DImageBackingFactoryBufferTest, WebNNOnlyFactoryValidation) {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device =
      gl::QueryD3D11DeviceObjectFromANGLE();
  ASSERT_TRUE(d3d11_device);

  auto webnn_factory = std::make_unique<D3DImageBackingFactory>(
      d3d11_device, shared_image_manager_.dxgi_shared_handle_manager(),
      GLFormatCaps(), GpuDriverBugWorkarounds(),
      /*enable_webnn_only_d3d_factory=*/true);

  constexpr auto kWebGpuTextureUsage = gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
                                       gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE;
  constexpr auto kWebGpuBufferUsage =
      gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER;
  constexpr auto kWebNnBufferUsage =
      gpu::SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER;
  constexpr auto kWebNnTextureUsage =
      gpu::SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
      gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE;

  // The WebNN-only factory must reject 2D WebGPU textures without WebNN tensor
  // usage, allowing them to fall through to other factories.
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebGpuTextureUsage, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 100), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));

  // The standard factory supports 2D WebGPU textures.
  EXPECT_TRUE(shared_image_factory_->IsSupported(
      kWebGpuTextureUsage, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 100), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));

  // The WebNN-only factory must reject standard WebGPU buffers that lack WebNN
  // tensor usage.
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebGpuBufferUsage, viz::SharedImageFormat(), gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // The standard factory supports standard WebGPU buffers.
  EXPECT_TRUE(shared_image_factory_->IsSupported(
      kWebGpuBufferUsage, viz::SharedImageFormat(), gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // WebNN tensors must be buffer-backed; 2D textures are rejected.
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnTextureUsage, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 100), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));
  EXPECT_FALSE(shared_image_factory_->IsSupported(
      kWebNnTextureUsage, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 100), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));

  // A valid WebNN tensor buffer with a single-plane format is supported by both
  // factories.
  EXPECT_TRUE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));
  EXPECT_TRUE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kR_F16, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // WebNN tensor buffers can have height > 1 because the factory flattens them.
  EXPECT_TRUE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 2),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // Standard WebGPU buffers cannot have height > 1.
  EXPECT_FALSE(shared_image_factory_->IsSupported(
      kWebGpuBufferUsage, viz::SharedImageFormat(), gfx::Size(100, 2),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // Disallowed usages for WebNN tensor buffer return false.
  constexpr auto kWebNnBufferWithDisallowedUsage =
      kWebNnBufferUsage | gpu::SHARED_IMAGE_USAGE_GLES2_READ;
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnBufferWithDisallowedUsage, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 1), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));

  // WebNN buffer with SCANOUT must be rejected.
  constexpr auto kWebNnBufferWithScanout =
      kWebNnBufferUsage | gpu::SHARED_IMAGE_USAGE_SCANOUT;
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnBufferWithScanout, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 1), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));
  EXPECT_FALSE(shared_image_factory_->IsSupported(
      kWebNnBufferWithScanout, viz::SinglePlaneFormat::kRGBA_8888,
      gfx::Size(100, 1), /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, /*pixel_data=*/{}));

  // WebNN tensors must be single-plane and uncompressed.
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::MultiPlaneFormat::kNV12, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kY210, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));

  // Buffers must reject non-empty GMB types (e.g. DXGI_SHARED_HANDLE).
  EXPECT_FALSE(shared_image_factory_->IsSupported(
      kWebGpuBufferUsage, viz::SharedImageFormat(), gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::DXGI_SHARED_HANDLE, GrContextType::kGL,
      /*pixel_data=*/{}));
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::DXGI_SHARED_HANDLE, GrContextType::kGL,
      /*pixel_data=*/{}));

  // Buffers must reject non-empty initial pixel data.
  constexpr uint8_t kInitialData[] = {0x12, 0x34, 0x56, 0x78};
  EXPECT_FALSE(shared_image_factory_->IsSupported(
      kWebGpuBufferUsage, viz::SharedImageFormat(), gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      kInitialData));
  EXPECT_FALSE(webnn_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      kInitialData));

  // Buffers must reject if no D3D device is present.
  auto no_device_factory = std::make_unique<D3DImageBackingFactory>(
      nullptr, shared_image_manager_.dxgi_shared_handle_manager(),
      GLFormatCaps(), GpuDriverBugWorkarounds(),
      /*enable_webnn_only_d3d_factory=*/true);
  EXPECT_FALSE(no_device_factory->IsSupported(
      kWebNnBufferUsage, viz::SinglePlaneFormat::kRGBA_8888, gfx::Size(100, 1),
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      /*pixel_data=*/{}));
}

// Disabled by default as it requires DX11.
TEST_F(D3DImageBackingFactoryTest, DISABLED_CreateGpuMemoryBuffer) {
  for (auto format : {
           viz::SinglePlaneFormat::kRGBA_8888,
           viz::SinglePlaneFormat::kRGBX_8888,
           viz::SinglePlaneFormat::kBGRA_8888,
           viz::SinglePlaneFormat::kBGRX_8888,
       }) {
    gfx::BufferUsage usages[] = {
        gfx::BufferUsage::GPU_READ,
        gfx::BufferUsage::SCANOUT,
    };
    for (auto usage : usages) {
      gfx::GpuMemoryBufferHandle handle =
          D3DImageBackingFactory::CreateGpuMemoryBufferHandle(
              /*io_runner=*/nullptr, gfx::Size(2, 2), format, usage);
      EXPECT_EQ(handle.type, gfx::DXGI_SHARED_HANDLE);
    }
  }
}

}  // namespace gpu
