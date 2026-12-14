// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/egl_image_backing_factory.h"

#include <array>
#include <thread>

#include "base/bits.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/dawn_image_representation_unittest_common.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_image_test_base.h"
#include "gpu/command_buffer/service/shared_image/test_utils.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_preferences.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSurface.h"
#include "third_party/skia/include/gpu/ganesh/SkImageGanesh.h"
#include "third_party/skia/include/private/chromium/GrPromiseImageTexture.h"
#include "ui/gfx/color_space.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/gl_surface_egl.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_factory.h"
#include "ui/gl/scoped_gl_framebuffer.h"

#if BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
#include <dawn/native/DawnNative.h>
#include <dawn/native/OpenGLBackend.h>
#include <dawn/webgpu_cpp.h>
#endif  // BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

namespace gpu {
namespace {

using ::testing::ElementsAre;
using ::testing::TestParamInfo;
using ::testing::Values;
using ::testing::WithParamInterface;

#if BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
using ::testing::ElementsAreArray;
#endif  // BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

bool IsEglImageSupported() {
  // Creating a context and making it current to initialize dynamic bindings
  // which is needed to query extensions from current gl driver.
  scoped_refptr<gl::GLSurface> surface = gl::init::CreateOffscreenGLSurface(
      gl::GetDefaultDisplayEGL(), gfx::Size());
  DCHECK(surface);
  scoped_refptr<gl::GLContext> context =
      gl::init::CreateGLContext(nullptr, surface.get(), gl::GLContextAttribs());
  DCHECK(context);
  bool result = context->MakeCurrent(surface.get());
  DCHECK(result);

  // Check the required extensions to support egl images.
  auto* egl_display = gl::GetDefaultDisplayEGL();
  if (egl_display && egl_display->ext->b_EGL_KHR_image_base &&
      egl_display->ext->b_EGL_KHR_gl_texture_2D_image &&
      egl_display->ext->b_EGL_KHR_fence_sync &&
      gl::g_current_gl_driver->ext.b_GL_OES_EGL_image) {
    return true;
  }
  return false;
}

void CreateSharedContext(const GpuDriverBugWorkarounds& workarounds,
                         scoped_refptr<gl::GLSurface>& surface,
                         scoped_refptr<gl::GLContext>& context,
                         scoped_refptr<SharedContextState>& context_state) {
  surface = gl::init::CreateOffscreenGLSurface(gl::GetDefaultDisplayEGL(),
                                               gfx::Size());
  ASSERT_TRUE(surface);
  context =
      gl::init::CreateGLContext(nullptr, surface.get(), gl::GLContextAttribs());
  ASSERT_TRUE(context);
  bool result = context->MakeCurrent(surface.get());
  ASSERT_TRUE(result);

  context_state = base::MakeRefCounted<SharedContextState>(
      context,
      /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
      GrContextType::kGL);
  context_state->InitializeSkia(GpuPreferences(), workarounds);
  context_state->InitializeGL(GpuPreferences(), workarounds, GpuFeatureInfo());
}

class EGLImageBackingFactoryTest : public SharedImageTestBase {
 public:
  EGLImageBackingFactoryTest() : SharedImageTestBase(/*is_thread_safe=*/true) {}
  ~EGLImageBackingFactoryTest() override = default;

  void SetUp() override {
    if (!IsEglImageSupported()) {
      GTEST_SKIP();
    }

    ASSERT_NO_FATAL_FAILURE(InitializeContext(GrContextType::kGL));

    backing_factory_ = std::make_unique<EGLImageBackingFactory>(
        gpu_preferences_, gpu_workarounds_, context_state_->feature_info());

    supports_etc1_ = context_state_->feature_info()
                         ->validators()
                         ->compressed_texture_format.IsValid(GL_ETC1_RGB8_OES);
  }

 protected:
  std::unique_ptr<SharedImageBacking> CreateBacking(
      SharedImageUsageSet usage,
      const gfx::Size& size = gfx::Size(4, 4),
      viz::SharedImageFormat format = viz::SinglePlaneFormat::kRGBA_8888,
      bool is_thread_safe = true,
      base::span<const uint8_t> initial_data = {}) {
    SharedImageInfo info(format, size, gfx::ColorSpace::CreateSRGB(),
                         kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType, usage,
                         "TestLabel");
    if (!initial_data.empty()) {
      return backing_factory_->CreateSharedImage(Mailbox::Generate(), info,
                                                 is_thread_safe, initial_data);
    }
    return backing_factory_->CreateSharedImage(
        Mailbox::Generate(), info, kNullSurfaceHandle, is_thread_safe);
  }

  std::unique_ptr<SharedImageRepresentationFactoryRef> CreateSharedImage(
      SharedImageUsageSet usage,
      const gfx::Size& size = gfx::Size(4, 4),
      viz::SharedImageFormat format = viz::SinglePlaneFormat::kRGBA_8888,
      bool is_thread_safe = true,
      base::span<const uint8_t> initial_data = {}) {
    auto backing =
        CreateBacking(usage, size, format, is_thread_safe, initial_data);
    if (!backing) {
      return nullptr;
    }
    return shared_image_manager_.Register(std::move(backing),
                                          &memory_type_tracker_);
  }

#if BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
  static constexpr wgpu::FeatureName kRequiredDawnFeatures[] = {
      wgpu::FeatureName::DawnInternalUsages,
  };

  wgpu::Device CreateDawnOpenGLESDevice() {
    static constexpr auto kTimedWaitAny =
        wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor instance_desc = {
        .requiredFeatureCount = 1,
        .requiredFeatures = &kTimedWaitAny,
    };
    dawn::native::Instance instance(&instance_desc);

    wgpu::RequestAdapterOptions adapter_options;
    adapter_options.backendType = wgpu::BackendType::OpenGLES;
    adapter_options.featureLevel = wgpu::FeatureLevel::Compatibility;
    // Share Chrome's EGL display & GL proc loader with Dawn so EGLImages
    // created on Chrome's ANGLE display are importable by Dawn (mirroring
    // WebGPUDecoderImpl in production).
    dawn::native::opengl::RequestAdapterOptionsGetGLProc get_gl_proc = {};
    get_gl_proc.getProc = gl::GetGLProcAddress;
    gl::GLDisplayEGL* gl_display = gl::GLSurfaceEGL::GetGLDisplayEGL();
    get_gl_proc.display =
        gl_display ? gl_display->GetDisplay() : EGL_NO_DISPLAY;
    adapter_options.nextInChain = &get_gl_proc;
    std::vector<dawn::native::Adapter> adapters =
        instance.EnumerateAdapters(&adapter_options);
    if (adapters.empty()) {
      return nullptr;
    }

    wgpu::DeviceDescriptor device_descriptor;
    device_descriptor.requiredFeatureCount = std::size(kRequiredDawnFeatures);
    device_descriptor.requiredFeatures = kRequiredDawnFeatures;
    wgpu::Device device =
        wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));
    // Dawn made its own EGL context current; restore ours so ProduceDawn()
    // (which creates a GL sibling on the current context) and subsequent GL
    // work use the original display/context.
    EXPECT_TRUE(
        context_state_->MakeCurrent(gl_surface_.get(), /*needs_gl=*/true));
    return device;
  }

  void WriteTexture(const wgpu::Device& device,
                    const wgpu::Texture& texture,
                    const gfx::Size& size,
                    uint8_t fill_byte = 0x41) {
    const uint32_t bytes_per_row = static_cast<uint32_t>(size.width()) * 4;
    std::vector<uint8_t> write_data(bytes_per_row * size.height(), fill_byte);
    wgpu::TexelCopyTextureInfo dst = {
        .texture = texture,
    };
    wgpu::TexelCopyBufferLayout data_layout = {
        .bytesPerRow = bytes_per_row,
        .rowsPerImage = static_cast<uint32_t>(size.height()),
    };
    wgpu::Extent3D write_size = {static_cast<uint32_t>(size.width()),
                                 static_cast<uint32_t>(size.height()), 1};
    device.GetQueue().WriteTexture(&dst, write_data.data(), write_data.size(),
                                   &data_layout, &write_size);
  }

  void ExpectSkiaReadRejected(const Mailbox& mailbox) {
    ASSERT_TRUE(
        context_state_->MakeCurrent(gl_surface_.get(), /*needs_gl=*/true));
    auto skia_representation = shared_image_representation_factory_.ProduceSkia(
        mailbox, context_state_);
    ASSERT_TRUE(skia_representation);
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    EXPECT_FALSE(skia_representation->BeginScopedReadAccess(&begin_semaphores,
                                                            &end_semaphores));
  }

  void CheckSkiaPixels(const Mailbox& mailbox,
                       const gfx::Size& size,
                       const std::array<uint8_t, 4>& expected_color) {
    ASSERT_TRUE(
        context_state_->MakeCurrent(gl_surface_.get(), /*needs_gl=*/true));
    auto skia_representation = shared_image_representation_factory_.ProduceSkia(
        mailbox, context_state_);
    ASSERT_NE(skia_representation, nullptr);

    std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess>
        scoped_read_access =
            skia_representation->BeginScopedReadAccess(nullptr, nullptr);
    EXPECT_TRUE(scoped_read_access);

    auto* promise_texture = scoped_read_access->promise_image_texture();
    GrBackendTexture backend_texture = promise_texture->backendTexture();

    EXPECT_TRUE(backend_texture.isValid());
    EXPECT_EQ(size.width(), backend_texture.width());
    EXPECT_EQ(size.height(), backend_texture.height());

    // Create an Sk Image from GrBackendTexture.
    auto sk_image = SkImages::BorrowTextureFrom(
        context_state_->gr_context(), backend_texture, kTopLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType, kOpaque_SkAlphaType, nullptr);

    const SkImageInfo dst_info =
        SkImageInfo::Make(size.width(), size.height(), kRGBA_8888_SkColorType,
                          kOpaque_SkAlphaType, nullptr);

    const size_t num_pixels = static_cast<size_t>(size.width()) * size.height();
    std::vector<uint8_t> dst_pixels(num_pixels * 4);

    // Read back pixels from Sk Image.
    EXPECT_TRUE(sk_image->readPixels(dst_info, dst_pixels.data(),
                                     dst_info.minRowBytes(), 0, 0));

    auto dst_pixels_span = base::span(dst_pixels);
    for (size_t i = 0; i < num_pixels; i++) {
      auto pixel = dst_pixels_span.subspan(i * 4u, 4u);
      EXPECT_THAT(pixel, ElementsAreArray(expected_color));
    }
  }

  void CheckDawnPixels(wgpu::Texture texture,
                       const wgpu::Device& device,
                       const gfx::Size& size,
                       const std::array<uint8_t, 4>& expected_color) const {
    uint32_t buffer_stride = base::bits::AlignUp(
        base::checked_cast<uint32_t>(size.width()) * 4, 256u);
    size_t buffer_size = static_cast<size_t>(size.height()) * buffer_stride;
    wgpu::BufferDescriptor buffer_desc{
        .usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead,
        .size = buffer_size};
    wgpu::Buffer buffer = device.CreateBuffer(&buffer_desc);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    auto src =
        wgpu::TexelCopyTextureInfo{.texture = texture, .origin = {0, 0, 0}};
    auto dst = wgpu::TexelCopyBufferInfo{
        .layout = {.bytesPerRow = buffer_stride}, .buffer = buffer};
    auto copy_size = wgpu::Extent3D{static_cast<uint32_t>(size.width()),
                                    static_cast<uint32_t>(size.height()), 1};
    encoder.CopyTextureToBuffer(&src, &dst, &copy_size);
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);

    wgpu::FutureWaitInfo wait_info{
        buffer.MapAsync(wgpu::MapMode::Read, 0, buffer_desc.size,
                        wgpu::CallbackMode::WaitAnyOnly,
                        [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
                          ASSERT_EQ(status, wgpu::MapAsyncStatus::Success);
                        })};
    wgpu::WaitStatus status = device.GetAdapter().GetInstance().WaitAny(
        1, &wait_info, std::numeric_limits<uint64_t>::max());
    DCHECK(status == wgpu::WaitStatus::Success);

    // SAFETY: buffer.GetConstMappedRange() returns a pointer to a mapped range
    // of size buffer_size.
    auto dst_pixels_span = UNSAFE_BUFFERS(base::span(
        reinterpret_cast<const uint8_t*>(buffer.GetConstMappedRange()),
        buffer_size));
    for (size_t row = 0; row < static_cast<size_t>(size.height()); row++) {
      for (size_t col = 0; col < static_cast<size_t>(size.width()); col++) {
        auto pixel =
            dst_pixels_span.subspan(row * buffer_stride + col * 4u, 4u);
        EXPECT_THAT(pixel, ElementsAreArray(expected_color));
      }
    }
  }
#endif  // BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

  bool supports_etc1_ = false;
};

TEST_F(EGLImageBackingFactoryTest, CompressedFormatRequiresInitialData) {
  if (!supports_etc1_) {
    GTEST_SKIP() << "ETC1 not supported";
  }

  auto format = viz::SinglePlaneFormat::kETC1;
  gfx::Size size(64, 64);
  // Note: The specific usage doesn't matter here as long as it's supported by
  // GLTextureImageBacking.
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;

  // Compressed textures cannot be cleared so they must be created with initial
  // pixel data.
  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_FALSE(supported);

  // With correctly sized initial data the format is supported.
  size_t required_size = format.MaybeEstimatedSizeInBytes(size).value();
  std::vector<uint8_t> initial_data(required_size);
  supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, initial_data);
  EXPECT_TRUE(supported);
}

class EGLImageBackingFactoryThreadSafeTest
    : public EGLImageBackingFactoryTest,
      public WithParamInterface<viz::SharedImageFormat> {
 public:
  void SetUp() override {
    EGLImageBackingFactoryTest::SetUp();

#if BUILDFLAG(IS_ANDROID)
    if (use_passthrough()) {
      // TODO(crbug.com/40278643): fix this tests to work with passthrough.
      GTEST_SKIP();
    }
#endif
  }

  viz::SharedImageFormat get_format() { return GetParam(); }
};

class CreateAndValidateSharedImageRepresentations {
 public:
  CreateAndValidateSharedImageRepresentations(
      SharedImageBackingFactory* backing_factory,
      viz::SharedImageFormat format,
      bool is_thread_safe,
      SharedImageManager* shared_image_manager,
      MemoryTypeTracker* memory_type_tracker,
      SharedImageRepresentationFactory* shared_image_representation_factory,
      SharedContextState* context_state,
      bool upload_initial_data);
  ~CreateAndValidateSharedImageRepresentations();

  gfx::Size size() { return size_; }
  Mailbox mailbox() { return mailbox_; }

 private:
  gfx::Size size_;
  Mailbox mailbox_;
  std::unique_ptr<SharedImageBacking> backing_;
  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image_;
};

// Intent of this test is to create at thread safe backing and test if all
// representations are working.
TEST_P(EGLImageBackingFactoryThreadSafeTest, BasicThreadSafe) {
  CreateAndValidateSharedImageRepresentations shared_image(
      backing_factory_.get(), get_format(), /*is_thread_safe=*/true,
      &shared_image_manager_, &memory_type_tracker_,
      &shared_image_representation_factory_, context_state_.get(),
      /*upload_initial_data=*/false);
}

// Intent of this test is to create at thread safe backing with initial pixel
// data and test if all representations are working.
TEST_P(EGLImageBackingFactoryThreadSafeTest, BasicInitialData) {
  CreateAndValidateSharedImageRepresentations shared_image(
      backing_factory_.get(), get_format(), /*is_thread_safe=*/true,
      &shared_image_manager_, &memory_type_tracker_,
      &shared_image_representation_factory_, context_state_.get(),
      /*upload_initial_data=*/true);
}

// Intent of this test is to use the shared image mailbox system by 2 different
// threads each running their own GL context which are not part of same shared
// group. One thread will be writing to the backing and other thread will be
// reading from it.
TEST_P(EGLImageBackingFactoryThreadSafeTest, OneWriterOneReader) {
  // Create it on 1st SharedContextState |context_state_|.
  CreateAndValidateSharedImageRepresentations shared_image(
      backing_factory_.get(), get_format(), /*is_thread_safe=*/true,
      &shared_image_manager_, &memory_type_tracker_,
      &shared_image_representation_factory_, context_state_.get(),
      /*upload_initial_data=*/false);

  auto mailbox = shared_image.mailbox();
  auto size = shared_image.size();

  // Writer will write to the backing. We will create a GLTexture representation
  // and write green color to it.
  auto gl_representation =
      shared_image_representation_factory_.ProduceGLTexture(mailbox);
  EXPECT_TRUE(gl_representation);

  // Begin writing to the underlying texture of the backing via ScopedAccess.
  std::unique_ptr<GLTextureImageRepresentation::ScopedAccess>
      writer_scoped_access = gl_representation->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READWRITE_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kNo);

  DCHECK(writer_scoped_access);

  // Create an FBO.
  gl::GLApi* api = gl::g_current_gl_context;
  gl::ScopedGLFramebuffer fbo = gl::CreateScopedGLFramebuffer(api);
  api->glBindFramebufferEXTFn(GL_FRAMEBUFFER, fbo.get());

  // Attach the texture to FBO.
  api->glFramebufferTexture2DEXTFn(
      GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
      gl_representation->GetTexture()->target(),
      gl_representation->GetTexture()->service_id(), 0);

  // Set the clear color to green.
  api->glClearColorFn(0.0f, 1.0f, 0.0f, 1.0f);
  api->glClearFn(GL_COLOR_BUFFER_BIT);
  gl_representation->GetTexture()->SetLevelCleared(
      gl_representation->GetTexture()->target(), 0, true);

  // End writing.
  writer_scoped_access.reset();
  gl_representation.reset();

  // Read from the backing in a separate thread. Read is done via
  // SkiaGLImageRepresentation. ReadPixels() creates/produces a
  // SkiaGLImageRepresentation which in turn wraps a
  // GLTextureImageRepresentation when for GL mode. Hence testing reading via
  // SkiaGLImageRepresentation is equivalent to testing via
  // GLTextureImageRepresentation.
  std::vector<uint8_t> dst_pixels;

  // Launch 2nd thread.
  std::thread second_thread([&]() {
    scoped_refptr<gl::GLSurface> surface2;
    scoped_refptr<gl::GLContext> context2;
    scoped_refptr<SharedContextState> context_state2;
    GpuDriverBugWorkarounds workarounds;
    CreateSharedContext(workarounds, surface2, context2, context_state2);

    // Do ReadPixels() on 2nd SharedContextState |context_state2|.
    dst_pixels = ReadPixels(mailbox, size, context_state2.get(),
                            &shared_image_representation_factory_);

    // Clean up on this thread.
    context_state2->MakeCurrent(surface2.get(), /*needs_gl=*/true);
    context_state2.reset();
    context2.reset();
    surface2.reset();
  });

  // Wait for this thread to be done.
  second_thread.join();

  // Compare the pixel values.
  ASSERT_GE(dst_pixels.size(), 4u);
  EXPECT_THAT(base::span(dst_pixels).first<4>(), ElementsAre(0, 255, 0, 255));
}

TEST_P(EGLImageBackingFactoryThreadSafeTest, UploadReadback) {
  const gfx::Size size(4, 4);
  auto backing = CreateBacking(
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE, size,
      get_format());
  ASSERT_NE(backing, nullptr);

  std::vector<uint8_t> src_pixels(size.width() * size.height() * 4, 0xFF);
  // Fill with some pattern.
  for (size_t i = 0; i < src_pixels.size(); ++i) {
    src_pixels[i] = static_cast<uint8_t>(i % 256);
  }

  SkImageInfo info = SkImageInfo::Make(
      size.width(), size.height(), kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  SkPixmap pixmap(info, src_pixels.data(), info.minRowBytes());

  // Upload
  EXPECT_TRUE(backing->UploadFromMemory({pixmap}));

  // Readback
  std::vector<uint8_t> dst_pixels(src_pixels.size(), 0);
  SkPixmap dst_pixmap(info, dst_pixels.data(), info.minRowBytes());
  EXPECT_TRUE(backing->ReadbackToMemory({dst_pixmap}));

  // Compare
  EXPECT_EQ(src_pixels, dst_pixels);
}

TEST_P(EGLImageBackingFactoryThreadSafeTest, UploadReadbackCrossThreadWithTLS) {
  const gfx::Size size(4, 4);
  auto backing = CreateBacking(
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE, size,
      get_format());
  ASSERT_NE(backing, nullptr);

  std::vector<uint8_t> src_pixels(size.width() * size.height() * 4, 0xFF);
  for (size_t i = 0; i < src_pixels.size(); ++i) {
    src_pixels[i] = static_cast<uint8_t>(i % 256);
  }

  SkImageInfo info = SkImageInfo::Make(
      size.width(), size.height(), kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  SkPixmap pixmap(info, src_pixels.data(), info.minRowBytes());

  std::vector<uint8_t> dst_pixels(src_pixels.size(), 0);
  SkPixmap dst_pixmap(info, dst_pixels.data(), info.minRowBytes());

  // Perform UploadFromMemory and ReadbackToMemory on a second thread where no
  // GL context is initially current, relying on the thread-local
  // SharedContextState to make its GL context current.
  std::thread second_thread([&]() {
    scoped_refptr<gl::GLSurface> surface2;
    scoped_refptr<gl::GLContext> context2;
    scoped_refptr<SharedContextState> context_state2;
    GpuDriverBugWorkarounds workarounds;
    CreateSharedContext(workarounds, surface2, context2, context_state2);
    SharedContextState::SetForCurrentThread(context_state2.get());

    // Release the GL context so UploadFromMemory must make it current via TLS.
    context2->ReleaseCurrent(surface2.get());
    EXPECT_EQ(gl::GLContext::GetCurrent(), nullptr);
    EXPECT_TRUE(backing->UploadFromMemory({pixmap}));

    // Release the GL context again via context_state2 (whose
    // last_current_surface_ was set by MakeCurrent() during UploadFromMemory)
    // so ReadbackToMemory must also make it current via TLS.
    context_state2->ReleaseCurrent(surface2.get());
    EXPECT_EQ(gl::GLContext::GetCurrent(), nullptr);
    EXPECT_TRUE(backing->ReadbackToMemory({dst_pixmap}));

    SharedContextState::ClearForCurrentThread();
    context_state2->MakeCurrent(surface2.get(), /*needs_gl=*/true);
    context_state2.reset();
    context2.reset();
    surface2.reset();
  });

  second_thread.join();
  EXPECT_EQ(src_pixels, dst_pixels);
}

TEST_P(EGLImageBackingFactoryThreadSafeTest,
       ReadbackWithStaleNativeEGLContext) {
  const auto mailbox = Mailbox::Generate();
  const auto format = get_format();
  const gfx::Size size(4, 4);
  const auto color_space = gfx::ColorSpace::CreateSRGB();
  const gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  const gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE;

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       usage, "TestLabel"},
      surface_handle, /*is_thread_safe=*/true);
  ASSERT_NE(backing, nullptr);

  std::vector<uint8_t> src_pixels(size.width() * size.height() * 4, 0xFF);
  for (size_t i = 0; i < src_pixels.size(); ++i) {
    src_pixels[i] = static_cast<uint8_t>(i % 256);
  }

  SkImageInfo info = SkImageInfo::Make(
      size.width(), size.height(), kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  SkPixmap pixmap(info, src_pixels.data(), info.minRowBytes());

  std::vector<uint8_t> dst_pixels(src_pixels.size(), 0);
  SkPixmap dst_pixmap(info, dst_pixels.data(), info.minRowBytes());

  EXPECT_TRUE(backing->UploadFromMemory({pixmap}));

  // Simulate third-party code (such as Dawn's OpenGL ES backend) changing the
  // native EGL context without updating gl::GLContext::GetCurrent().
  SharedContextState::SetForCurrentThread(context_state_.get());
  base::ScopedClosureRunner cleanup(base::BindOnce(
      [](scoped_refptr<SharedContextState> state,
         scoped_refptr<gl::GLSurface> surface) {
        SharedContextState::ClearForCurrentThread();
        state->MakeCurrent(surface.get(), /*needs_gl=*/true);
      },
      context_state_, gl_surface_));

  ASSERT_EQ(gl::GLContext::GetCurrent(), gl_context_.get());
  ASSERT_TRUE(gl_context_->IsCurrent(nullptr));

  // Unbind the native EGL context directly so gl::GLContext::GetCurrent()
  // stays non-null while the native EGL context no longer matches it.
  EGLDisplay display = eglGetCurrentDisplay();
  ASSERT_NE(display, EGL_NO_DISPLAY);
  ASSERT_TRUE(
      eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT));
  ASSERT_EQ(gl::GLContext::GetCurrent(), gl_context_.get());
  ASSERT_FALSE(gl_context_->IsCurrent(nullptr));

  EXPECT_TRUE(backing->ReadbackToMemory({dst_pixmap}));
  EXPECT_TRUE(gl::GLContext::GetCurrent()->IsCurrent(nullptr));
  EXPECT_EQ(src_pixels, dst_pixels);
}

#if BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

// TODO(crbug.com/332947916): fix these tests to run on Android/GLES
#if !BUILDFLAG(IS_ANDROID)

// Test to check interaction between Dawn and skia GL representations.
TEST_P(EGLImageBackingFactoryThreadSafeTest, Dawn_SkiaGL) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn Device";
  }

  const gfx::Size size(1, 1);
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      CreateSharedImage(
          SHARED_IMAGE_USAGE_WEBGPU_WRITE | SHARED_IMAGE_USAGE_DISPLAY_READ,
          size);
  ASSERT_NE(factory_ref, nullptr);

  // Clear the shared image to green using Dawn.
  {
    auto dawn_representation = shared_image_representation_factory_.ProduceDawn(
        factory_ref->mailbox(), device, wgpu::BackendType::OpenGLES, {},
        context_state_);
    ASSERT_TRUE(dawn_representation);

    auto scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::RenderAttachment,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_access);

    wgpu::RenderPassColorAttachment color_desc;
    color_desc.view = scoped_access->texture().CreateView();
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

  CheckSkiaPixels(factory_ref->mailbox(), size, {0, 255, 0, 255});
}

// Check an EGLImage wrapped and sampled in Dawn.
TEST_P(EGLImageBackingFactoryThreadSafeTest, Dawn_SampledTexture) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn Device";
  }

  const gfx::Size size(1, 1);
  constexpr std::array<uint8_t, 4> kPixelData = {0x80, 0x40, 0x20, 0x10};
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      CreateSharedImage(
          SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE,
          size, viz::SinglePlaneFormat::kRGBA_8888, /*is_thread_safe=*/true,
          kPixelData);
  ASSERT_NE(factory_ref, nullptr);

  {
    // Create a DawnImageRepresentation using the OpenGLES backend.
    auto dawn_representation = shared_image_representation_factory_.ProduceDawn(
        factory_ref->mailbox(), device, wgpu::BackendType::OpenGLES, {},
        context_state_);
    ASSERT_TRUE(dawn_representation);

    auto scoped_access = dawn_representation->BeginScopedAccess(
        wgpu::TextureUsage::TextureBinding,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_access);

    wgpu::TextureDescriptor attachmentDesc;
    attachmentDesc.usage =
        wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
    attachmentDesc.size = {1, 1, 1};
    attachmentDesc.format = wgpu::TextureFormat::RGBA8Unorm;

    wgpu::Texture attachment = device.CreateTexture(&attachmentDesc);

    wgpu::RenderPassColorAttachment colorAttachmentDesc;
    colorAttachmentDesc.view = attachment.CreateView();
    colorAttachmentDesc.resolveTarget = nullptr;
    colorAttachmentDesc.loadOp = wgpu::LoadOp::Clear;
    colorAttachmentDesc.storeOp = wgpu::StoreOp::Store;
    colorAttachmentDesc.clearValue = {0, 255, 0, 255};

    wgpu::RenderPassDescriptor renderPassDesc = {};
    renderPassDesc.colorAttachmentCount = 1;
    renderPassDesc.colorAttachments = &colorAttachmentDesc;
    renderPassDesc.depthStencilAttachment = nullptr;

    // Render pipeline
    constexpr char kVS[] = R"(
struct VertexOut {
@location(0) tex_coord : vec2 <f32>,
@builtin(position) position : vec4f,
}

@vertex fn main(
@builtin(vertex_index) vertex_index : u32,
) -> VertexOut {
const pos = array(
    vec2f(-1.0, -1.0),
    vec2f( 3.0, -1.0),
    vec2f(-1.0,  3.0));

var out_vert: VertexOut;
out_vert.position = vec4f(pos[vertex_index], 0.0, 1.0);
out_vert.tex_coord = vec2f(out_vert.position.xy * 0.5) + vec2f(0.5, 0.5);

return out_vert;
}
  )";

    constexpr char kFS[] = R"(
@group(0) @binding(0) var smp : sampler;
@group(0) @binding(1) var tex : texture_2d<f32>;

@fragment fn main(@location(0) tex_coord : vec2f) -> @location(0) vec4f {
return textureSample(tex, smp, tex_coord);
}
  )";

    auto render_pipeline = CreateRenderPipeline(
        device, CreateShaderModule(device, kVS),
        CreateShaderModule(device, kFS), wgpu::TextureFormat::RGBA8Unorm);
    ASSERT_NE(render_pipeline, nullptr);

    wgpu::SamplerDescriptor sampler_desc;
    auto sampler = device.CreateSampler(&sampler_desc);
    ASSERT_NE(sampler, nullptr);

    std::array<wgpu::BindGroupEntry, 2> bind_group_entries;
    bind_group_entries[0].binding = 0;
    bind_group_entries[0].sampler = sampler;
    bind_group_entries[1].binding = 1;
    bind_group_entries[1].textureView = scoped_access->texture().CreateView();

    wgpu::BindGroupDescriptor bind_group_desc;
    bind_group_desc.entryCount = 2;
    bind_group_desc.entries = bind_group_entries.data();
    bind_group_desc.layout = render_pipeline.GetBindGroupLayout(0);

    auto bind_group = device.CreateBindGroup(&bind_group_desc);
    ASSERT_NE(bind_group, nullptr);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPassDesc);
    pass.SetPipeline(render_pipeline);
    pass.SetBindGroup(0, bind_group);
    pass.Draw(6, 1, 0, 0);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();

    wgpu::Queue queue = device.GetQueue();
    queue.Submit(1, &commands);

    CheckDawnPixels(attachment, device, size, kPixelData);
  }

  ASSERT_TRUE(
      context_state_->MakeCurrent(gl_surface_.get(), /*needs_gl=*/true));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Verify that DawnEGLImageRepresentation::BeginAccess includes `internal_usage`
// when computing the inner GL access mode.
TEST_P(EGLImageBackingFactoryThreadSafeTest, Dawn_WriteUnderReadLock_POC) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn Device";
  }

  // Leave the backing uncleared so Dawn will lazy-clear (an internal write) on
  // first sample. IsCleared()==false is what a renderer using
  // WEBGPU_MAILBOX_DISCARD would arrange.
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      CreateSharedImage(
          SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE |
          SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_DISPLAY_READ);
  ASSERT_NE(factory_ref, nullptr);
  ASSERT_FALSE(factory_ref->IsCleared());

  // Produce the DawnEGLImageRepresentation and begin a scoped access with a
  // read-only public `usage` but a write-capable `internal_usage`.
  auto dawn_representation = shared_image_representation_factory_.ProduceDawn(
      factory_ref->mailbox(), device, wgpu::BackendType::OpenGLES, {},
      context_state_);
  ASSERT_TRUE(dawn_representation);

  const wgpu::TextureUsage kReadOnlyUsage = wgpu::TextureUsage::TextureBinding;
  const wgpu::TextureUsage kWritableInternal =
      wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopyDst;

  auto dawn_access = dawn_representation->BeginScopedAccess(
      kReadOnlyUsage, kWritableInternal,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  ASSERT_TRUE(dawn_access)
      << "DawnEGLImageRepresentation::BeginAccess failed (egl wrap)";

  // While the Dawn access (which authorizes internal writes) is open, a second
  // GL representation tries to begin READ access on the same backing. With
  // correct locking this MUST be rejected (concurrent reader during a write).
  auto gl_reader =
      shared_image_representation_factory_.ProduceGLTexturePassthrough(
          factory_ref->mailbox());
  ASSERT_TRUE(gl_reader);

  auto reader_access = gl_reader->BeginScopedAccess(
      GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_FALSE(reader_access);

  reader_access.reset();
  gl_reader.reset();
  dawn_access.reset();
  dawn_representation.reset();
  ASSERT_TRUE(
      context_state_->MakeCurrent(gl_surface_.get(), /*needs_gl=*/true));
}

// Regression test for crbug.com/583618355: queue.WriteTexture() sets Dawn's
// subresource initialized bit eagerly while deferring the GL upload. Destroying
// the device before EndAccess() drops the upload and must leave an
// uninitialized SharedImage uncleared.
TEST_P(EGLImageBackingFactoryThreadSafeTest,
       DawnWriteTextureDestroyBeforeEndAccess_LeavesUncleared) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn Device";
  }

  const gfx::Size size(4, 4);
  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      CreateSharedImage(
          SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE |
              SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_DISPLAY_READ,
          size);
  ASSERT_NE(factory_ref, nullptr);
  ASSERT_FALSE(factory_ref->IsCleared());

  auto dawn_representation = shared_image_representation_factory_.ProduceDawn(
      factory_ref->mailbox(), device, wgpu::BackendType::OpenGLES, {},
      context_state_);
  ASSERT_TRUE(dawn_representation);

  auto dawn_access = dawn_representation->BeginScopedAccess(
      wgpu::TextureUsage::CopyDst,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  ASSERT_TRUE(dawn_access);

  WriteTexture(device, dawn_access->texture(), size);
  EXPECT_TRUE(dawn::native::IsTextureSubresourceInitialized(
      dawn_access->texture().Get(), 0, 1, 0, 1));

  device.Destroy();
  EXPECT_TRUE(dawn::native::IsDeviceLost(device.Get()));

  dawn_access.reset();
  dawn_representation.reset();

  EXPECT_FALSE(factory_ref->IsCleared());
  ExpectSkiaReadRejected(factory_ref->mailbox());
}

// Regression test for crbug.com/593855095: EGLImageBacking::ProduceDawn() must
// reject formats whose GL storage does not match Dawn's OpenGL format mapping
// (e.g. kRGBX_8888 / kBGRX_8888).
TEST_P(EGLImageBackingFactoryThreadSafeTest, DawnRejectsUnsupportedFormats) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn Device";
  }

  const gfx::Size size(4, 4);
  const SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE;

  // Supported format succeeds as a positive control.
  std::unique_ptr<SharedImageRepresentationFactoryRef> rgba_image =
      CreateSharedImage(usage, size, viz::SinglePlaneFormat::kRGBA_8888);
  ASSERT_TRUE(rgba_image);
  EXPECT_TRUE(shared_image_representation_factory_.ProduceDawn(
      rgba_image->mailbox(), device, wgpu::BackendType::OpenGLES, {},
      context_state_));

  // Unsupported formats that GL can allocate must still be rejected by
  // EGLImageBacking::ProduceDawn().
  bool tested_rgbx = false;
  for (auto format :
       {viz::SinglePlaneFormat::kRGBX_8888, viz::SinglePlaneFormat::kBGRX_8888,
        viz::SinglePlaneFormat::kRGBA_4444}) {
    if (!backing_factory_->CanCreateSharedImage(
            SHARED_IMAGE_USAGE_GLES2_READ, format, size, /*thread_safe=*/true,
            gfx::EMPTY_BUFFER, GrContextType::kGL, {})) {
      continue;
    }
    if (format == viz::SinglePlaneFormat::kRGBX_8888) {
      tested_rgbx = true;
    }
    std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
        CreateSharedImage(usage, size, format);
    ASSERT_TRUE(factory_ref) << format.ToString();
    EXPECT_FALSE(shared_image_representation_factory_.ProduceDawn(
        factory_ref->mailbox(), device, wgpu::BackendType::OpenGLES, {},
        context_state_))
        << format.ToString();
  }
  EXPECT_TRUE(tested_rgbx);
}

// Verify that if WrapExternalEGLImage() fails in
// DawnEGLImageRepresentation::BeginAccess(), the inner GL access is ended
// immediately instead of leaving the backing write-locked.
TEST_P(EGLImageBackingFactoryThreadSafeTest, DawnWrapFailureReleasesGLAccess) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn Device";
  }

  std::unique_ptr<SharedImageRepresentationFactoryRef> factory_ref =
      CreateSharedImage(SHARED_IMAGE_USAGE_WEBGPU_READ |
                        SHARED_IMAGE_USAGE_WEBGPU_WRITE |
                        SHARED_IMAGE_USAGE_GLES2_READ);
  ASSERT_TRUE(factory_ref);

  // Pass an incompatible view format so Dawn's WrapExternalEGLImage() fails
  // validation and returns nullptr.
  auto dawn_representation = shared_image_representation_factory_.ProduceDawn(
      factory_ref->mailbox(), device, wgpu::BackendType::OpenGLES,
      {wgpu::TextureFormat::R8Unorm}, context_state_);
  ASSERT_TRUE(dawn_representation);

  auto dawn_access = dawn_representation->BeginScopedAccess(
      wgpu::TextureUsage::CopyDst,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_FALSE(dawn_access);

  // While `dawn_representation` is still alive, a GL reader must succeed
  // because the failed Dawn BeginAccess() ended its inner GL write access.
  auto gl_reader =
      shared_image_representation_factory_.ProduceGLTexturePassthrough(
          factory_ref->mailbox());
  ASSERT_TRUE(gl_reader);
  auto reader_access = gl_reader->BeginScopedAccess(
      GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_TRUE(reader_access);
}
#endif  // BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

CreateAndValidateSharedImageRepresentations::
    CreateAndValidateSharedImageRepresentations(
        SharedImageBackingFactory* backing_factory,
        viz::SharedImageFormat format,
        bool is_thread_safe,
        SharedImageManager* shared_image_manager,
        MemoryTypeTracker* memory_type_tracker,
        SharedImageRepresentationFactory* shared_image_representation_factory,
        SharedContextState* context_state,
        bool upload_initial_data)
    : size_(256, 256) {
  // Make the context current.
  DCHECK(context_state);
  EXPECT_TRUE(
      context_state->MakeCurrent(context_state->surface(), true /* needs_gl*/));
  mailbox_ = Mailbox::Generate();
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  SkAlphaType alpha_type = kPremul_SkAlphaType;
  gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;

  // SHARED_IMAGE_USAGE_DISPLAY_READ for modeling skia read via the display
  // compositor and SHARED_IMAGE_USAGE_RASTER_WRITE for modeling skia write via
  // raster. Tests that use this class also write to the created SharedImage via
  // GL.
  gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_GLES2_WRITE | SHARED_IMAGE_USAGE_RASTER_WRITE;
  if (!is_thread_safe) {
    usage |= SHARED_IMAGE_USAGE_DISPLAY_READ;
  }
  if (upload_initial_data) {
    size_t required_size = format.MaybeEstimatedSizeInBytes(size_).value();
    std::vector<uint8_t> initial_data(required_size);
    backing_ = backing_factory->CreateSharedImage(
        mailbox_,
        {format, size_, color_space, surface_origin, alpha_type, usage,
         "TestLabel"},
        /*is_thread_safe=*/true, initial_data);
  } else {
    backing_ = backing_factory->CreateSharedImage(
        mailbox_,
        {format, size_, color_space, surface_origin, alpha_type, usage,
         "TestLabel"},
        surface_handle, is_thread_safe);
  }

  // As long as either |chromium_image_ar30| or |chromium_image_ab30| is
  // enabled, we can create a non-scanout SharedImage with format
  // viz::SinglePlaneFormat::{BGRA,RGBA}_1010102.
  const bool supports_ar30 =
      context_state->feature_info()->feature_flags().chromium_image_ar30;
  const bool supports_ab30 =
      context_state->feature_info()->feature_flags().chromium_image_ab30;
  if ((format == viz::SinglePlaneFormat::kBGRA_1010102 ||
       format == viz::SinglePlaneFormat::kRGBA_1010102) &&
      !supports_ar30 && !supports_ab30) {
    EXPECT_FALSE(backing_);
    return;
  }
  EXPECT_TRUE(backing_);
  if (!backing_)
    return;

  // Check clearing.
  if (!backing_->IsCleared()) {
    backing_->SetCleared();
    EXPECT_TRUE(backing_->IsCleared());
  }

  GLenum expected_target = GL_TEXTURE_2D;
  shared_image_ =
      shared_image_manager->Register(std::move(backing_), memory_type_tracker);

  // Create and validate GLTexture representation.
  auto gl_representation =
      shared_image_representation_factory->ProduceGLTexture(mailbox_);

  EXPECT_TRUE(gl_representation);
  EXPECT_TRUE(gl_representation->GetTexture()->service_id());
  EXPECT_EQ(expected_target, gl_representation->GetTexture()->target());
  EXPECT_EQ(size_, gl_representation->size());
  EXPECT_EQ(format, gl_representation->format());
  EXPECT_EQ(color_space, gl_representation->color_space());
  EXPECT_EQ(usage, gl_representation->usage());
  gl_representation.reset();

  // Create and Validate Skia Representations.
  auto skia_representation =
      shared_image_representation_factory->ProduceSkia(mailbox_, context_state);
  EXPECT_TRUE(skia_representation);
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;

  std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess>
      scoped_write_access;
  scoped_write_access = skia_representation->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kNo);
  // We use |supports_ar30| and |supports_ab30| to detect RGB10A2/BGR10A2
  // support. It's possible Skia might support these formats even if the Chrome
  // feature flags are false. We just check here that the feature flags don't
  // allow Chrome to do something that Skia doesn't support.
  if ((format != viz::SinglePlaneFormat::kBGRA_1010102 || supports_ar30) &&
      (format != viz::SinglePlaneFormat::kRGBA_1010102 || supports_ab30)) {
    EXPECT_TRUE(scoped_write_access);
    if (!scoped_write_access)
      return;
    auto* surface = scoped_write_access->surface();
    EXPECT_TRUE(surface);
    if (!surface)
      return;
    EXPECT_EQ(size_.width(), surface->width());
    EXPECT_EQ(size_.height(), surface->height());
  }
  EXPECT_TRUE(begin_semaphores.empty());
  EXPECT_TRUE(end_semaphores.empty());
  scoped_write_access.reset();

  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> scoped_read_access;
  scoped_read_access = skia_representation->BeginScopedReadAccess(
      &begin_semaphores, &end_semaphores);
  auto* promise_texture = scoped_read_access->promise_image_texture();
  EXPECT_TRUE(promise_texture);
  EXPECT_TRUE(begin_semaphores.empty());
  EXPECT_TRUE(end_semaphores.empty());
  GrBackendTexture backend_texture = promise_texture->backendTexture();
  EXPECT_TRUE(backend_texture.isValid());
  EXPECT_EQ(size_.width(), backend_texture.width());
  EXPECT_EQ(size_.height(), backend_texture.height());
  scoped_read_access.reset();
  skia_representation.reset();
}

CreateAndValidateSharedImageRepresentations::
    ~CreateAndValidateSharedImageRepresentations() {
  shared_image_.reset();
}

// High bit depth rendering is not supported on Android.
const auto kSharedImageFormats = Values(viz::SinglePlaneFormat::kRGBA_8888);

std::string TestParamToString(
    const TestParamInfo<viz::SharedImageFormat>& param_info) {
  const viz::SharedImageFormat format = param_info.param;
  return format.ToString();
}

INSTANTIATE_TEST_SUITE_P(Service,
                         EGLImageBackingFactoryThreadSafeTest,
                         kSharedImageFormats,
                         TestParamToString);

}  // anonymous namespace
}  // namespace gpu
