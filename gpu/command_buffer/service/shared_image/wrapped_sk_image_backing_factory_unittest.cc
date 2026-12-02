// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/wrapped_sk_image_backing_factory.h"

#include <array>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "build/build_config.h"
#include "cc/test/pixel_comparator.h"
#include "cc/test/pixel_test_utils.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/feature_info.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/compound_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_image_test_base.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_finch_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "third_party/skia/include/gpu/ganesh/SkImageGanesh.h"
#include "third_party/skia/include/gpu/ganesh/SkSurfaceGanesh.h"
#include "third_party/skia/include/private/chromium/GrPromiseImageTexture.h"
#include "ui/gfx/skia_span_util.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_context_stub.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/gl_surface_stub.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_factory.h"

#if BUILDFLAG(ENABLE_VULKAN)
#include "gpu/command_buffer/service/vulkan_in_process_context_provider.h"
#include "gpu/vulkan/vulkan_device_queue.h"
#include "gpu/vulkan/vulkan_fence_helper.h"
#include "gpu/vulkan/vulkan_implementation.h"
#endif

namespace gpu {
namespace {

constexpr GrSurfaceOrigin kSurfaceOrigin = kTopLeft_GrSurfaceOrigin;
constexpr auto kColorSpace = gfx::ColorSpace::CreateSRGB();
constexpr SharedImageUsageSet kUsage =
    SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_RASTER_READ |
    SHARED_IMAGE_USAGE_RASTER_WRITE | SHARED_IMAGE_USAGE_CPU_UPLOAD;

class WrappedSkImageBackingFactoryTest
    : public SharedImageTestBase,
      public testing::WithParamInterface<
          std::tuple<viz::SharedImageFormat, GrContextType>> {
 public:
  WrappedSkImageBackingFactoryTest() = default;
  ~WrappedSkImageBackingFactoryTest() override = default;

  viz::SharedImageFormat GetFormat() { return std::get<0>(GetParam()); }
  GrContextType GetGrContextType() { return std::get<1>(GetParam()); }

  void SetUp() override {
    auto gr_context_type = GetGrContextType();
    if (gr_context_type == GrContextType::kGraphiteDawn &&
        !IsGraphiteSupported()) {
      GTEST_SKIP() << "Graphite/Dawn not supported";
    }
    ASSERT_NO_FATAL_FAILURE(InitializeContext(gr_context_type));

    auto format = GetFormat();
    if (gr_context_type == GrContextType::kGL &&
        format == viz::SinglePlaneFormat::kBGRA_8888 &&
        !context_state_->feature_info()
             ->feature_flags()
             .ext_texture_format_bgra8888) {
      // We don't support GL context with Dawn for now.
      GTEST_SKIP();
    }

    // We don't support RGBA_4444 as format is not supported with Dawn.
    if (gr_context_type == GrContextType::kGraphiteDawn &&
        format == viz::SinglePlaneFormat::kRGBA_4444) {
      GTEST_SKIP();
    }

    backing_factory_ =
        std::make_unique<WrappedSkImageBackingFactory>(context_state_);
  }
};

// Verify creation and Skia access works as expected.
TEST_P(WrappedSkImageBackingFactoryTest, Basic) {
  auto format = GetFormat();
  auto mailbox = Mailbox::Generate();
  gfx::Size size(100, 100);

  bool supported = backing_factory_->CanCreateSharedImage(
      kUsage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      gr_context_type(), {});
  ASSERT_TRUE(supported);

  const SkAlphaType alpha_type = GetAlphaType(format);
  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, kColorSpace, kSurfaceOrigin, alpha_type, kUsage,
       "TestLabel"},
      gpu::kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  // Validate SkiaImageRepresentation works.
  auto skia_representation = shared_image_representation_factory_.ProduceSkia(
      mailbox, context_state_.get());
  EXPECT_TRUE(skia_representation);

  // Validate scoped write access works.
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto scoped_write_access = skia_representation->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  ASSERT_TRUE(scoped_write_access);
  EXPECT_TRUE(begin_semaphores.empty());
  EXPECT_TRUE(end_semaphores.empty());

  for (int plane = 0; plane < format.NumberOfPlanes(); ++plane) {
    auto* surface = scoped_write_access->surface(plane);
    ASSERT_TRUE(surface);

    auto plane_size = format.GetPlaneSize(plane, size);
    EXPECT_EQ(plane_size.width(), surface->width());
    EXPECT_EQ(plane_size.height(), surface->height());
  }

  scoped_write_access.reset();

  // Must be cleared before read access.
  skia_representation->SetCleared();

  // Validate scoped read access works.
  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> scoped_read_access;
  scoped_read_access = skia_representation->BeginScopedReadAccess(
      &begin_semaphores, &end_semaphores);
  EXPECT_TRUE(begin_semaphores.empty());
  EXPECT_TRUE(end_semaphores.empty());

  if (gr_context()) {
    for (int plane = 0; plane < format.NumberOfPlanes(); ++plane) {
      auto* promise_texture = scoped_read_access->promise_image_texture(plane);
      ASSERT_TRUE(promise_texture);
      GrBackendTexture backend_texture = promise_texture->backendTexture();
      EXPECT_TRUE(backend_texture.isValid());

      auto plane_size = format.GetPlaneSize(plane, size);
      EXPECT_EQ(plane_size.width(), backend_texture.width());
      EXPECT_EQ(plane_size.height(), backend_texture.height());
    }
  } else {
    ASSERT_TRUE(context_state_->graphite_shared_context());
    for (int plane = 0; plane < format.NumberOfPlanes(); ++plane) {
      auto graphite_texture = scoped_read_access->graphite_texture(plane);
      EXPECT_TRUE(graphite_texture.isValid());

      auto plane_size = format.GetPlaneSize(plane, size);
      EXPECT_EQ(plane_size.width(), graphite_texture.dimensions().width());
      EXPECT_EQ(plane_size.height(), graphite_texture.dimensions().height());
    }
  }

  scoped_read_access.reset();
  skia_representation.reset();
}

// Verify that pixel upload works as expected.
TEST_P(WrappedSkImageBackingFactoryTest, Upload) {
  auto format = GetFormat();
  auto mailbox = Mailbox::Generate();
  gfx::Size size(100, 100);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, kColorSpace, kSurfaceOrigin, GetAlphaType(format), kUsage,
       "TestLabel"},
      gpu::kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  std::vector<SkBitmap> bitmaps = AllocateRedBitmaps(format, size);

  // Upload pixels and set cleared.
  ASSERT_TRUE(backing->UploadFromMemory(GetSkPixmaps(bitmaps)));
  backing->SetCleared();

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  VerifyPixelsWithReadback(mailbox, bitmaps);
}

TEST_P(WrappedSkImageBackingFactoryTest, UploadAndReadback) {
  auto format = GetFormat();
  auto mailbox = Mailbox::Generate();
  gfx::Size size(100, 100);

  const SkAlphaType alpha_type = GetAlphaType(format);
  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, kColorSpace, kSurfaceOrigin, alpha_type, kUsage,
       "TestLabel"},
      gpu::kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  std::vector<SkBitmap> upload_bitmaps = AllocateRedBitmaps(format, size);
  std::vector<SkPixmap> upload_pixmaps = GetSkPixmaps(upload_bitmaps);

  // Upload.
  ASSERT_TRUE(backing->UploadFromMemory(upload_pixmaps));
  backing->SetCleared();

  // Allocate destination bitmaps.
  int num_planes = format.NumberOfPlanes();
  std::vector<SkBitmap> readback_bitmaps(num_planes);
  for (int plane = 0; plane < num_planes; ++plane) {
    SkColorType plane_color_type = viz::ToClosestSkColorType(format, plane);
    gfx::Size plane_size = format.GetPlaneSize(plane, size);
    readback_bitmaps[plane].allocPixels(SkImageInfo::Make(
        plane_size.width(), plane_size.height(), plane_color_type, alpha_type));
  }
  std::vector<SkPixmap> readback_pixmaps = GetSkPixmaps(readback_bitmaps);

  // Readback.
  ASSERT_TRUE(backing->ReadbackToMemory(readback_pixmaps));

  // Verify.
  for (int plane = 0; plane < num_planes; ++plane) {
    EXPECT_TRUE(cc::MatchesBitmap(readback_bitmaps[plane],
                                  upload_bitmaps[plane],
                                  cc::ExactPixelComparator()))
        << "plane=" << plane;
  }
}

// Verify that creating, uploading/reading back, and destroying a backing leaves
// whichever GL context and surface were current beforehand still current.
TEST_P(WrappedSkImageBackingFactoryTest, RestoresPreviouslyCurrentGLContext) {
  if (GetGrContextType() != GrContextType::kGL) {
    GTEST_SKIP() << "Only relevant when Skia uses GL";
  }

  auto format = GetFormat();
  gfx::Size size(100, 100);
  SharedImageInfo si_info(format, size, kColorSpace, kSurfaceOrigin,
                          GetAlphaType(format), kUsage, "TestLabel");

  // Use a different context and surface from the SharedContextState's.
  scoped_refptr<gl::GLSurface> other_surface =
      gl::init::CreateOffscreenGLSurface(gl::GetDefaultDisplayEGL(),
                                         gfx::Size());
  ASSERT_TRUE(other_surface);
  scoped_refptr<gl::GLContext> other_context = gl::init::CreateGLContext(
      nullptr, other_surface.get(), gl::GLContextAttribs());
  ASSERT_TRUE(other_context);
  ASSERT_TRUE(other_context->MakeCurrent(other_surface.get()));

  auto backing = backing_factory_->CreateSharedImage(
      Mailbox::Generate(), si_info, gpu::kNullSurfaceHandle,
      /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);
  EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
  EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());

  std::vector<SkBitmap> upload_bitmaps = AllocateRedBitmaps(format, size);
  ASSERT_TRUE(backing->UploadFromMemory(GetSkPixmaps(upload_bitmaps)));
  backing->SetCleared();
  EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
  EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());

  int num_planes = format.NumberOfPlanes();
  std::vector<SkBitmap> readback_bitmaps(num_planes);
  for (int plane = 0; plane < num_planes; ++plane) {
    SkColorType plane_color_type = viz::ToClosestSkColorType(format, plane);
    gfx::Size plane_size = format.GetPlaneSize(plane, size);
    readback_bitmaps[plane].allocPixels(
        SkImageInfo::Make(plane_size.width(), plane_size.height(),
                          plane_color_type, GetAlphaType(format)));
  }
  ASSERT_TRUE(backing->ReadbackToMemory(GetSkPixmaps(readback_bitmaps)));
  EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
  EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());

  backing.reset();
  EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
  EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());

  if (format.is_single_plane()) {
    std::vector<SkBitmap> bitmaps = AllocateRedBitmaps(format, size);
    auto pixels = gfx::SkPixmapToSpan(bitmaps[0].pixmap());
    backing = backing_factory_->CreateSharedImage(
        Mailbox::Generate(), si_info, /*is_thread_safe=*/false, pixels);
    ASSERT_TRUE(backing);
    EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
    EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());

    backing.reset();
    EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
    EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());
  }

  ASSERT_TRUE(gl_context_->MakeCurrent(gl_surface_.get()));
}

// Verify that WrappedSkImageBacking and WrappedGraphiteTextureBacking enforce
// exclusive write access and prevent concurrent read/write access across
// multiple representations, while allowing concurrent read access.
TEST_P(WrappedSkImageBackingFactoryTest, AccessExclusivity) {
  if (!base::FeatureList::IsEnabled(
          features::kWrappedSkiaBackingExclusiveAccess)) {
    GTEST_SKIP() << "Exclusive access is disabled";
  }

  auto format = GetFormat();
  auto mailbox = Mailbox::Generate();
  gfx::Size size(100, 100);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, kColorSpace, kSurfaceOrigin, GetAlphaType(format), kUsage,
       "TestLabel"},
      gpu::kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  auto rep1 = shared_image_representation_factory_.ProduceSkia(
      mailbox, context_state_.get());
  auto rep2 = shared_image_representation_factory_.ProduceSkia(
      mailbox, context_state_.get());
  ASSERT_TRUE(rep1);
  ASSERT_TRUE(rep2);

  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;

  // 1. Concurrent write access while write access is active must fail.
  auto write1 = rep1->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  ASSERT_TRUE(write1);
  EXPECT_FALSE(rep2->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes));
  EXPECT_FALSE(rep2->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes,
      /*use_sk_surface=*/false));

  // 2. Read access while write access is active must fail.
  rep1->SetCleared();
  EXPECT_FALSE(rep2->BeginScopedReadAccess(&begin_semaphores, &end_semaphores));

  write1.reset();

  // 3. Concurrent read access must succeed, and write access while read access
  // is active must fail.
  auto read1 = rep1->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
  ASSERT_TRUE(read1);
  auto read2 = rep2->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
  ASSERT_TRUE(read2);

  auto rep3 = shared_image_representation_factory_.ProduceSkia(
      mailbox, context_state_.get());
  ASSERT_TRUE(rep3);
  EXPECT_FALSE(rep3->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes));

  read1.reset();
  // Still one active reader (`read2`), so write access must still fail.
  EXPECT_FALSE(rep3->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes));

  read2.reset();
  // All readers finished; write access must now succeed.
  auto write3 = rep3->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  EXPECT_TRUE(write3);
}

// Verify that WrappedSkImageBacking and WrappedSkImageBackingFactory enforce
// access stream and context compatibility checks.
TEST_P(WrappedSkImageBackingFactoryTest,
       SupportsAccessAndIsSupportedForAccessStream) {
  if (GetGrContextType() != GrContextType::kGL) {
    GTEST_SKIP() << "Test is specific to Ganesh (GL)";
  }

  auto format = GetFormat();
  AccessParams params;
  params.context_state = context_state_;

  // 1. Check WrappedSkImageBackingFactory::IsSupportedForAccessStream.
  EXPECT_TRUE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kSkia, format, &params));
  EXPECT_FALSE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kGL, format, &params));
  EXPECT_FALSE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kDawn, format, &params));
  EXPECT_FALSE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kOverlay, format, &params));
  EXPECT_FALSE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kVulkan, format, &params));
  EXPECT_FALSE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kMemory, format, &params));

  // A different or non-Ganesh context_state (without a GrDirectContext) should
  // not be supported.
  auto other_share_group = base::MakeRefCounted<gl::GLShareGroup>();
  auto other_surface = base::MakeRefCounted<gl::GLSurfaceStub>();
  auto other_context =
      base::MakeRefCounted<gl::GLContextStub>(other_share_group.get());
  CHECK(other_context->Initialize(other_surface.get(), {}));
  auto other_context_state = base::MakeRefCounted<SharedContextState>(
      other_share_group, other_surface, other_context,
      /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
      GrContextType::kGL);
  other_context_state->MarkContextLost();
  AccessParams other_params;
  other_params.context_state = other_context_state;
  EXPECT_FALSE(backing_factory_->IsSupportedForAccessStream(
      SharedImageAccessStream::kSkia, format, &other_params));

  // 2. Check WrappedSkImageBacking::SupportsAccess.
  auto mailbox = Mailbox::Generate();
  gfx::Size size(100, 100);
  const SkAlphaType alpha_type = GetAlphaType(format);
  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, kColorSpace, kSurfaceOrigin, alpha_type, kUsage,
       "TestLabel"},
      gpu::kNullSurfaceHandle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  EXPECT_TRUE(backing->SupportsAccess(SharedImageAccessStream::kSkia, params));
  EXPECT_FALSE(backing->SupportsAccess(SharedImageAccessStream::kGL, params));
  EXPECT_FALSE(backing->SupportsAccess(SharedImageAccessStream::kDawn, params));
  EXPECT_FALSE(
      backing->SupportsAccess(SharedImageAccessStream::kOverlay, params));
  EXPECT_FALSE(
      backing->SupportsAccess(SharedImageAccessStream::kVulkan, params));
  EXPECT_FALSE(
      backing->SupportsAccess(SharedImageAccessStream::kMemory, params));

  // Non-Ganesh context_state (without a GrDirectContext) should fail.
  EXPECT_FALSE(
      backing->SupportsAccess(SharedImageAccessStream::kSkia, other_params));
}

// Verify that when a SharedImage is initially backed by WrappedSkImageBacking
// within CompoundImageBacking, requesting a GL representation correctly causes
// CompoundImageBacking to dynamically allocate a GL-compatible backing because
// WrappedSkImageBacking reports that it does not support GL access.
TEST_P(WrappedSkImageBackingFactoryTest,
       CompoundImageBackingDynamicGLAllocation) {
  if (GetGrContextType() != GrContextType::kGL) {
    GTEST_SKIP() << "Test is specific to Ganesh (GL)";
  }

  auto format = GetFormat();
  if (format != viz::SinglePlaneFormat::kRGBA_8888) {
    GTEST_SKIP() << "Test is scoped to RGBA_8888";
  }

  SharedImageFactory factory(gpu_preferences_, gpu_workarounds_,
                             GpuFeatureInfo(), context_state_.get(),
                             &shared_image_manager_, nullptr,
                             /*is_for_display_compositor=*/false);

  auto mailbox = Mailbox::Generate();
  gfx::Size size(100, 100);
  // GLES2 usage is required by SharedImageManager::ProduceGLTexture*().
  SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE |
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_GLES2_READ;

  // WrappedSkImageBackingFactory doesn't advertise GLES2 usage with Ganesh, so
  // SharedImageFactory wouldn't pick it for `usage`. Register it as the testing
  // factory to force the initial backing to be a WrappedSkImageBacking, then
  // unregister it so that the dynamic allocation below goes through the real
  // backing factories.
  factory.RegisterSharedImageBackingFactoryForTesting(backing_factory_.get());
  bool created = factory.CreateSharedImage(
      mailbox,
      SharedImageInfo(format, size, kColorSpace, kSurfaceOrigin,
                      kPremul_SkAlphaType, usage, "TestLabel"),
      gpu::kNullSurfaceHandle);
  factory.RegisterSharedImageBackingFactoryForTesting(nullptr);
  ASSERT_TRUE(created);

  // Initialize pixel data via Skia representation while context_state_ is
  // current.
  {
    auto skia_rep = shared_image_representation_factory_.ProduceSkia(
        mailbox, context_state_);
    ASSERT_TRUE(skia_rep);
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    auto scoped_write = skia_rep->BeginScopedWriteAccess(
        /*final_msaa_count=*/1, SkSurfaceProps(), &begin_semaphores,
        &end_semaphores, SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_TRUE(scoped_write);
    auto* surface = scoped_write->surface();
    ASSERT_TRUE(surface);
    surface->getCanvas()->clear(SkColors::kRed);
    context_state_->FlushWriteAccess(scoped_write.get());
    context_state_->SubmitIfNecessary(std::move(end_semaphores),
                                      /*need_graphite_submit=*/false);
    skia_rep->SetCleared();
  }

  // Use a different context and surface from the SharedContextState's before
  // accessing the GL representation.
  scoped_refptr<gl::GLSurface> other_surface =
      gl::init::CreateOffscreenGLSurface(gl::GetDefaultDisplayEGL(),
                                         gfx::Size());
  ASSERT_TRUE(other_surface);
  scoped_refptr<gl::GLContext> other_context = gl::init::CreateGLContext(
      nullptr, other_surface.get(), gl::GLContextAttribs());
  ASSERT_TRUE(other_context);
  ASSERT_TRUE(other_context->MakeCurrent(other_surface.get()));

  {
    if (use_passthrough()) {
      auto gl_rep =
          shared_image_representation_factory_.ProduceGLTexturePassthrough(
              mailbox);
      ASSERT_TRUE(gl_rep);
      EXPECT_EQ(gl_rep->format(), format);
      EXPECT_EQ(gl_rep->size(), size);
      auto scoped_access = gl_rep->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kNo);
      ASSERT_TRUE(scoped_access);
      EXPECT_NE(gl_rep->GetTexturePassthrough(/*plane_index=*/0), nullptr);
      EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
      EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());
    } else {
      auto gl_rep =
          shared_image_representation_factory_.ProduceGLTexture(mailbox);
      ASSERT_TRUE(gl_rep);
      EXPECT_EQ(gl_rep->format(), format);
      EXPECT_EQ(gl_rep->size(), size);
      auto scoped_access = gl_rep->BeginScopedAccess(
          GL_SHARED_IMAGE_ACCESS_MODE_READ_CHROMIUM,
          SharedImageRepresentation::AllowUnclearedAccess::kNo);
      ASSERT_TRUE(scoped_access);
      EXPECT_NE(gl_rep->GetTexture(/*plane_index=*/0), nullptr);
      EXPECT_EQ(gl::GLContext::GetCurrent(), other_context.get());
      EXPECT_EQ(gl::GLSurface::GetCurrent(), other_surface.get());
    }
  }

  EXPECT_TRUE(factory.DestroySharedImage(mailbox));
  ASSERT_TRUE(gl_context_->MakeCurrent(gl_surface_.get()));
}

std::string TestParamToString(
    const testing::TestParamInfo<
        std::tuple<viz::SharedImageFormat, GrContextType>>& param_info) {
  std::string format = std::get<0>(param_info.param).ToTestParamString();
  std::string context_type =
      (std::get<1>(param_info.param) == GrContextType::kGL) ? "GL"
                                                            : "GraphiteDawn";
  return context_type + "_" + format;
}

// BGRA_1010102 fails to create backing. BGRX_8888 and BGR_565 "work" but Skia
// just thinks is RGBX_8888 and RGB_565 respectively so upload doesn't work.
// TODO(kylechar): Add RGBA_F16 where it works.
const auto kFormats = ::testing::Values(viz::SinglePlaneFormat::kR_8,
                                        viz::SinglePlaneFormat::kRG_88,
                                        viz::SinglePlaneFormat::kRGBA_4444,
                                        viz::SinglePlaneFormat::kRGBA_8888,
                                        viz::SinglePlaneFormat::kBGRA_8888,
                                        viz::SinglePlaneFormat::kRGBX_8888,
                                        viz::SinglePlaneFormat::kRGBA_1010102,
                                        viz::MultiPlaneFormat::kNV12,
                                        viz::MultiPlaneFormat::kYV12,
                                        viz::MultiPlaneFormat::kI420);

INSTANTIATE_TEST_SUITE_P(
    ,
    WrappedSkImageBackingFactoryTest,
    testing::Combine(kFormats,
                     testing::Values(GrContextType::kGL,
                                     GrContextType::kGraphiteDawn)),
    TestParamToString);

#if BUILDFLAG(IS_WIN)
// ProduceVideo() with a D3D11 device is only supported on Windows. These tests
// verify the interaction between D3D video textures and
// WrappedGraphiteTextureBacking inside CompoundImageBacking.
class CompoundImageBackingWithWrappedSkImageTest
    : public WrappedSkImageBackingFactoryTest {
 public:
  void SetUp() override {
    WrappedSkImageBackingFactoryTest::SetUp();
    if (IsSkipped()) {
      return;
    }
    if (!context_state_->graphite_shared_context()) {
      // TODO(crbug.com/577947820): Support Ganesh WrappedSkImageBacking in this
      // test.
      GTEST_SKIP()
          << "Requires WrappedSkImageBacking::SupportsAccess() on Ganesh";
    }
    factory_ = std::make_unique<SharedImageFactory>(
        gpu_preferences_, gpu_workarounds_, GpuFeatureInfo(),
        context_state_.get(), &shared_image_manager_, nullptr,
        /*is_for_display_compositor=*/false);
  }

  void TearDown() override {
    if (factory_) {
      factory_->DestroyAllSharedImages(true);
      factory_.reset();
    }
    WrappedSkImageBackingFactoryTest::TearDown();
  }

 protected:
  void VerifyD3D11VideoPixel(ID3D11Device* d3d11_device,
                             VideoImageRepresentation* representation,
                             base::span<const uint8_t, 4> expected_pixel) {
    auto read_access = representation->BeginScopedReadAccess();
    ASSERT_NE(read_access, nullptr);
    D3D11TextureAndArrayIndex video_texture = read_access->GetD3D11Texture();
    ASSERT_NE(video_texture.texture, nullptr);

    D3D11_TEXTURE2D_DESC desc = {};
    video_texture.texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_texture;
    ASSERT_HRESULT_SUCCEEDED(
        d3d11_device->CreateTexture2D(&desc, nullptr, &staging_texture));

    Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
    d3d11_device->GetImmediateContext(&device_context);
    device_context->CopySubresourceRegion(staging_texture.Get(), 0, 0, 0, 0,
                                          video_texture.texture.Get(),
                                          video_texture.array_index, nullptr);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    ASSERT_HRESULT_SUCCEEDED(device_context->Map(staging_texture.Get(), 0,
                                                 D3D11_MAP_READ, 0, &mapped));
    // SAFETY: `staging_texture` is a 64x64 RGBA8 texture, so `mapped.pData` has
    // at least 4 bytes for the first pixel.
    auto first_pixel = UNSAFE_BUFFERS(
        base::span(static_cast<const uint8_t*>(mapped.pData), 4u));
    EXPECT_EQ(first_pixel, expected_pixel);
    device_context->Unmap(staging_texture.Get(), 0);
  }

  std::unique_ptr<SharedImageFactory> factory_;
};

// Verifies that calling ProduceVideo() on a SharedImage with dynamic backing
// allocation enabled reads the initialized pixels from the initial backing
// rather than uninitialized memory from the dynamically allocated backing.
TEST_P(CompoundImageBackingWithWrappedSkImageTest,
       ProduceVideoDynamicBackingAllocationReadsInitializedPixels) {
  constexpr gfx::Size size(64, 64);
  const auto format = GetFormat();
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_RASTER_WRITE |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  constexpr std::array<uint8_t, 4> kGreen = {0, 255, 0, 255};
  std::vector<uint8_t> pixel_data(size.width() * size.height() * 4);
  for (size_t i = 0; i < pixel_data.size(); i += 4) {
    pixel_data[i + 0] = kGreen[0];
    pixel_data[i + 1] = kGreen[1];
    pixel_data[i + 2] = kGreen[2];
    pixel_data[i + 3] = kGreen[3];
  }

  SharedImageInfo si_info(format, size, kColorSpace, kSurfaceOrigin,
                          kPremul_SkAlphaType, usage,
                          "ProduceVideoDynamicTest");
  ASSERT_TRUE(factory_->CreateSharedImage(mailbox, si_info, pixel_data));

  auto d3d11_device = context_state_->GetD3D11Device();
  ASSERT_TRUE(d3d11_device);

  auto representation = shared_image_manager_.ProduceVideo(
      d3d11_device, mailbox, &memory_type_tracker_);
  ASSERT_NE(representation, nullptr);

  VerifyD3D11VideoPixel(d3d11_device.Get(), representation.get(), kGreen);

  representation.reset();
  EXPECT_TRUE(factory_->DestroySharedImage(mailbox));
}

// Verifies that calling ProduceVideo() on an initially uncleared SharedImage
// and then clearing it before BeginScopedReadAccess() reads the cleared pixels
// rather than uninitialized memory snapshotted during ProduceVideo().
TEST_P(CompoundImageBackingWithWrappedSkImageTest,
       ProduceVideoOnUnclearedSharedImageReadsLaterClearedPixels) {
  constexpr gfx::Size size(64, 64);
  const auto format = GetFormat();
  constexpr gpu::SharedImageUsageSet usage =
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_RASTER_WRITE |
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
  const gpu::Mailbox mailbox = gpu::Mailbox::Generate();

  SharedImageInfo si_info(format, size, kColorSpace, kSurfaceOrigin,
                          kPremul_SkAlphaType, usage,
                          "ProduceVideoUnclearedDynamicTest");
  ASSERT_TRUE(
      factory_->CreateSharedImage(mailbox, si_info, kNullSurfaceHandle));

  auto d3d11_device = context_state_->GetD3D11Device();
  ASSERT_TRUE(d3d11_device);

  // Call ProduceVideo() while the SharedImage is still uncleared.
  auto representation = shared_image_manager_.ProduceVideo(
      d3d11_device, mailbox, &memory_type_tracker_);
  ASSERT_NE(representation, nullptr);
  EXPECT_FALSE(representation->IsCleared());

  // Clear the SharedImage to solid green via Skia before reading video.
  auto skia_rep = shared_image_representation_factory_.ProduceSkia(
      mailbox, context_state_.get());
  ASSERT_NE(skia_rep, nullptr);
  {
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    auto skia_write = skia_rep->BeginScopedWriteAccess(
        &begin_semaphores, &end_semaphores,
        SharedImageRepresentation::AllowUnclearedAccess::kYes);
    ASSERT_NE(skia_write, nullptr);
    skia_write->surface()->getCanvas()->clear(SkColors::kGreen);
    context_state_->FlushWriteAccess(skia_write.get());
    context_state_->SubmitIfNecessary(std::move(end_semaphores),
                                      skia_write->NeedGraphiteContextSubmit());
    skia_rep->SetCleared();
  }
  skia_rep.reset();
  EXPECT_TRUE(representation->IsCleared());

  constexpr std::array<uint8_t, 4> kGreen = {0, 255, 0, 255};
  VerifyD3D11VideoPixel(d3d11_device.Get(), representation.get(), kGreen);

  representation.reset();
  EXPECT_TRUE(factory_->DestroySharedImage(mailbox));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    CompoundImageBackingWithWrappedSkImageTest,
    testing::Combine(testing::Values(viz::SinglePlaneFormat::kRGBA_8888),
                     testing::Values(GrContextType::kGL,
                                     GrContextType::kGraphiteDawn)),
    TestParamToString);
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENABLE_VULKAN)
class WrappedSkImageBackingDrDcVulkanTest : public SharedImageTestBase {};

// Verify that when a thread-safe WrappedSkImageBacking created on the GPU main
// context is wrapped for write access on the DrDC context, the underlying
// backend texture is retained until the DrDC command buffer has been submitted
// and completed on the GPU.
TEST_F(WrappedSkImageBackingDrDcVulkanTest,
       CrossContextWriteRetainsTextureUntilDrDcSubmitCompletes) {
  ASSERT_NO_FATAL_FAILURE(InitializeContext(GrContextType::kVulkan));

  auto* main_device_queue = vulkan_context_provider_->GetDeviceQueue();
  auto drdc_device_queue = std::make_unique<VulkanDeviceQueue>(
      vulkan_implementation_->GetVulkanInstance());
  ASSERT_TRUE(drdc_device_queue->InitializeForCompositorGpuThread(
      main_device_queue->GetVulkanPhysicalDevice(),
      main_device_queue->GetVulkanDevice(), main_device_queue->GetVulkanQueue(),
      main_device_queue->GetVulkanQueueLockContext(),
      main_device_queue->GetVulkanQueueIndex(),
      main_device_queue->enabled_extensions(),
      main_device_queue->enabled_device_features_2(),
      main_device_queue->vma_allocator()));
  auto drdc_vk_context_provider =
      VulkanInProcessContextProvider::CreateForCompositorGpuThread(
          vulkan_implementation_.get(), std::move(drdc_device_queue),
          /*sync_cpu_memory_limit=*/0);
  ASSERT_TRUE(drdc_vk_context_provider);

  auto drdc_context_state = base::MakeRefCounted<SharedContextState>(
      base::MakeRefCounted<gl::GLShareGroup>(), gl_surface_, gl_context_,
      /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
      GrContextType::kVulkan, drdc_vk_context_provider.get(),
      /*dawn_context_provider=*/nullptr, /*peak_memory_monitor=*/nullptr,
      /*direct_rendering_display_compositor_enabled=*/true,
      /*created_on_compositor_gpu_thread=*/true);
  ASSERT_TRUE(
      drdc_context_state->InitializeSkia(gpu_preferences_, gpu_workarounds_));

  auto backing_factory =
      std::make_unique<WrappedSkImageBackingFactory>(context_state_);
  constexpr gfx::Size kSize(64, 64);
  constexpr auto kFormat = viz::SinglePlaneFormat::kRGBA_8888;
  constexpr SharedImageUsageSet kDrDcUsage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
  const Mailbox mailbox = Mailbox::Generate();

  auto backing = backing_factory->CreateSharedImage(
      mailbox,
      {kFormat, kSize, kColorSpace, kSurfaceOrigin, kPremul_SkAlphaType,
       kDrDcUsage, "DrDcCrossContextWriteTest"},
      kNullSurfaceHandle, /*is_thread_safe=*/true);
  ASSERT_TRUE(backing);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  // Record and flush a clear on `drdc_context_state` before submitting.
  auto drdc_rep = shared_image_representation_factory_.ProduceSkia(
      mailbox, drdc_context_state);
  ASSERT_TRUE(drdc_rep);
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto scoped_write = drdc_rep->BeginScopedWriteAccess(
      /*final_msaa_count=*/1, SkSurfaceProps(), &begin_semaphores,
      &end_semaphores, SharedImageRepresentation::AllowUnclearedAccess::kYes);
  ASSERT_TRUE(scoped_write);
  scoped_write->surface()->getCanvas()->clear(SkColors::kGreen);
  drdc_context_state->gr_context()->flush(scoped_write->surface());
  scoped_write.reset();
  drdc_rep.reset();

  // Drop the SharedImage reference and run cleanup on the GPU main context.
  shared_image.reset();
  context_state_->FlushAndSubmit(/*sync_to_cpu=*/true);
  main_device_queue->GetFenceHelper()->PerformImmediateCleanup();

  // Submit `drdc_context_state`'s recorded work and run cleanup on both
  // contexts.
  EXPECT_TRUE(drdc_context_state->gr_context()->submit(GrSyncCpu::kYes));
  drdc_context_state->gr_context()->checkAsyncWorkCompletion();
  drdc_vk_context_provider->GetDeviceQueue()
      ->GetFenceHelper()
      ->PerformImmediateCleanup();

  context_state_->FlushAndSubmit(/*sync_to_cpu=*/true);
  main_device_queue->GetFenceHelper()->PerformImmediateCleanup();

  drdc_context_state.reset();
  drdc_vk_context_provider->Destroy();
}

// Verify that when a thread-safe WrappedSkImageBacking created on the GPU main
// context is read via ScopedReadAccess::CreateSkImage() on the DrDC context,
// the underlying backend texture is retained until the DrDC command buffer has
// been submitted and completed on the GPU, and the caller's release proc still
// runs.
TEST_F(WrappedSkImageBackingDrDcVulkanTest,
       CrossContextReadRetainsTextureUntilDrDcSubmitCompletes) {
  ASSERT_NO_FATAL_FAILURE(InitializeContext(GrContextType::kVulkan));

  auto* main_device_queue = vulkan_context_provider_->GetDeviceQueue();
  auto drdc_device_queue = std::make_unique<VulkanDeviceQueue>(
      vulkan_implementation_->GetVulkanInstance());
  ASSERT_TRUE(drdc_device_queue->InitializeForCompositorGpuThread(
      main_device_queue->GetVulkanPhysicalDevice(),
      main_device_queue->GetVulkanDevice(), main_device_queue->GetVulkanQueue(),
      main_device_queue->GetVulkanQueueLockContext(),
      main_device_queue->GetVulkanQueueIndex(),
      main_device_queue->enabled_extensions(),
      main_device_queue->enabled_device_features_2(),
      main_device_queue->vma_allocator()));
  auto drdc_vk_context_provider =
      VulkanInProcessContextProvider::CreateForCompositorGpuThread(
          vulkan_implementation_.get(), std::move(drdc_device_queue),
          /*sync_cpu_memory_limit=*/0);
  ASSERT_TRUE(drdc_vk_context_provider);

  auto drdc_context_state = base::MakeRefCounted<SharedContextState>(
      base::MakeRefCounted<gl::GLShareGroup>(), gl_surface_, gl_context_,
      /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
      GrContextType::kVulkan, drdc_vk_context_provider.get(),
      /*dawn_context_provider=*/nullptr, /*peak_memory_monitor=*/nullptr,
      /*direct_rendering_display_compositor_enabled=*/true,
      /*created_on_compositor_gpu_thread=*/true);
  ASSERT_TRUE(
      drdc_context_state->InitializeSkia(gpu_preferences_, gpu_workarounds_));

  auto backing_factory =
      std::make_unique<WrappedSkImageBackingFactory>(context_state_);
  constexpr gfx::Size kSize(64, 64);
  constexpr auto kFormat = viz::SinglePlaneFormat::kRGBA_8888;
  constexpr SharedImageUsageSet kDrDcUsage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
  const Mailbox mailbox = Mailbox::Generate();

  SkBitmap src_bitmap = MakeRedBitmap(kRGBA_8888_SkColorType, kSize);
  auto backing = backing_factory->CreateSharedImage(
      mailbox,
      {kFormat, kSize, kColorSpace, kSurfaceOrigin, kPremul_SkAlphaType,
       kDrDcUsage, "DrDcCrossContextReadTest"},
      /*is_thread_safe=*/true, gfx::SkPixmapToSpan(src_bitmap.pixmap()));
  ASSERT_TRUE(backing);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  // Sample the SharedImage on `drdc_context_state` via CreateSkImage() and
  // flush without submitting yet.
  auto drdc_target = SkSurfaces::RenderTarget(
      drdc_context_state->gr_context(), skgpu::Budgeted::kYes,
      SkImageInfo::Make(kSize.width(), kSize.height(), kRGBA_8888_SkColorType,
                        kPremul_SkAlphaType));
  ASSERT_TRUE(drdc_target);

  bool caller_release_called = false;
  auto caller_release_proc = [](void* context) {
    *static_cast<bool*>(context) = true;
  };
  {
    auto drdc_rep = shared_image_representation_factory_.ProduceSkia(
        mailbox, drdc_context_state);
    ASSERT_TRUE(drdc_rep);
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    auto scoped_read =
        drdc_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    ASSERT_TRUE(scoped_read);
    auto sk_image = scoped_read->CreateSkImage(
        drdc_context_state.get(), caller_release_proc, &caller_release_called);
    ASSERT_TRUE(sk_image);
    drdc_target->getCanvas()->drawImage(sk_image, 0, 0);
    drdc_context_state->gr_context()->flush(drdc_target.get());
  }

  // Drop the SharedImage reference and run cleanup on the GPU main context
  // before `drdc_context_state` submits.
  shared_image.reset();
  context_state_->FlushAndSubmit(/*sync_to_cpu=*/true);
  EXPECT_FALSE(caller_release_called);

  // Submit `drdc_context_state`'s recorded work and verify both the caller
  // release proc ran and the sampled pixels are intact.
  EXPECT_TRUE(drdc_context_state->gr_context()->submit(GrSyncCpu::kYes));
  drdc_context_state->gr_context()->checkAsyncWorkCompletion();
  EXPECT_TRUE(caller_release_called);

  SkBitmap dst_bitmap;
  dst_bitmap.allocPixels(src_bitmap.info());
  ASSERT_TRUE(drdc_target->readPixels(dst_bitmap, 0, 0));
  EXPECT_TRUE(
      cc::MatchesBitmap(dst_bitmap, src_bitmap, cc::ExactPixelComparator()));

  drdc_target.reset();
  drdc_context_state.reset();
  drdc_vk_context_provider->Destroy();
}
#endif  // BUILDFLAG(ENABLE_VULKAN)

class WrappedSkImageBackingFactoryUnsupportedFormatTest
    : public WrappedSkImageBackingFactoryTest {};

TEST_P(WrappedSkImageBackingFactoryUnsupportedFormatTest,
       CanCreateSharedImage) {
  EXPECT_FALSE(backing_factory_->CanCreateSharedImage(
      kUsage, GetFormat(), gfx::Size(100, 100), /*thread_safe=*/false,
      gfx::EMPTY_BUFFER, gr_context_type(), {}));
}

// Y210 has no SkColorType at the image size: each texel of its packed 4:2:2
// layout holds two pixels.
INSTANTIATE_TEST_SUITE_P(
    ,
    WrappedSkImageBackingFactoryUnsupportedFormatTest,
    testing::Combine(testing::Values(viz::SinglePlaneFormat::kY210),
                     testing::Values(GrContextType::kGL,
                                     GrContextType::kGraphiteDawn)),
    TestParamToString);

}  // namespace
}  // namespace gpu
