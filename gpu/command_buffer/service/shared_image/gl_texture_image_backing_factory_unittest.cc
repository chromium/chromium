// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/gl_texture_image_backing_factory.h"

#include <thread>
#include <vector>

#include "base/command_line.h"
#include "build/build_config.h"
#include "cc/test/pixel_comparator.h"
#include "cc/test/pixel_test_utils.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/service_utils.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_image_test_base.h"
#include "gpu/command_buffer/service/texture_manager.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_preferences.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSurface.h"
#include "third_party/skia/include/private/chromium/GrPromiseImageTexture.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_surface_egl.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/gl_version_info.h"
#include "ui/gl/progress_reporter.h"
#include "ui/gl/scoped_restore_texture.h"

#if BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
#include <dawn/native/DawnNative.h>
#include <dawn/native/OpenGLBackend.h>
#include <dawn/webgpu_cpp.h>
#endif  // BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

using testing::AtLeast;

namespace gpu {
namespace {

class MockProgressReporter : public gl::ProgressReporter {
 public:
  MockProgressReporter() = default;
  ~MockProgressReporter() override = default;

  // gl::ProgressReporter implementation.
  MOCK_METHOD0(ReportProgress, void());
};

class GLTextureImageBackingFactoryTestBase : public SharedImageTestBase {
 public:
  GLTextureImageBackingFactoryTestBase() = default;
  ~GLTextureImageBackingFactoryTestBase() override = default;

  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(InitializeContext(GrContextType::kGL));
    auto* feature_info = context_state_->feature_info();

    // Check if platform should support various formats.
    supports_r_rg_ =
        feature_info->validators()->texture_format.IsValid(GL_RED_EXT) &&
        feature_info->validators()->texture_format.IsValid(GL_RG_EXT);
    supports_rgba_f16_ =
        feature_info->validators()->pixel_type.IsValid(GL_HALF_FLOAT_OES) ||
        feature_info->gl_version_info().IsAtLeastGLES(3, 0);
    supports_ar30_ = feature_info->feature_flags().chromium_image_ar30;
    supports_ab30_ = feature_info->feature_flags().chromium_image_ab30;

    supports_bgra_ = feature_info->feature_flags().ext_texture_format_bgra8888;

    std::unique_ptr<GLTextureImageBackingFactory> backing_factory =
        std::make_unique<GLTextureImageBackingFactory>(
            gpu_preferences_, gpu_workarounds_, context_state_->feature_info(),
            &progress_reporter_);
    backing_factory->EnableSupportForAllMetalUsagesForTesting(true);
    backing_factory_ = std::move(backing_factory);
  }

  GLTextureImageBackingFactory* backing_factory() {
    return static_cast<GLTextureImageBackingFactory*>(backing_factory_.get());
  }

  bool IsFormatSupport(viz::SharedImageFormat format) const {
    if (format.is_multi_plane()) {
      if (!use_passthrough()) {
        // Validating command decoder doesn't work with multi-planar textures.
        return false;
      }
      return supports_r_rg_;
    }
    if (format == viz::SinglePlaneFormat::kR_8) {
      return supports_r_rg_;
    }
    if (format == viz::SinglePlaneFormat::kRGBA_F16) {
      return supports_rgba_f16_;
    }
    if (format == viz::SinglePlaneFormat::kBGRA_1010102 ||
        format == viz::SinglePlaneFormat::kRGBA_1010102) {
      return supports_ar30_ || supports_ab30_;
    }
    if (format == viz::SinglePlaneFormat::kBGRA_8888) {
      return supports_bgra_;
    }

    return true;
  }

 protected:
  ::testing::NiceMock<MockProgressReporter> progress_reporter_;
  bool supports_r_rg_ = false;
  bool supports_rgba_f16_ = false;
  bool supports_ar30_ = false;
  bool supports_ab30_ = false;
  bool supports_bgra_ = false;
};

// Non-parameterized tests.
class GLTextureImageBackingFactoryTest
    : public GLTextureImageBackingFactoryTestBase {};

// SharedImageFormat parameterized tests.
class GLTextureImageBackingFactoryWithFormatTest
    : public GLTextureImageBackingFactoryTest,
      public testing::WithParamInterface<viz::SharedImageFormat> {
 public:
  viz::SharedImageFormat get_format() { return GetParam(); }
};

// SharedImageFormat parameterized tests for initial data upload. Only a subset
// of formats support upload.
using GLTextureImageBackingFactoryInitialDataTest =
    GLTextureImageBackingFactoryWithFormatTest;

// SharedImageFormat parameterized tests for immutable storage across all
// single-plane formats.
using GLTextureImageBackingFactoryUncompressedFormatTest =
    GLTextureImageBackingFactoryWithFormatTest;

// SharedImageFormat parameterized tests with a factory that supports pixel
// upload.
class GLTextureImageBackingFactoryWithUploadTest
    : public GLTextureImageBackingFactoryTestBase,
      public testing::WithParamInterface<viz::SharedImageFormat> {
 public:
  viz::SharedImageFormat get_format() { return GetParam(); }
};

using GLTextureImageBackingFactoryWithReadbackTest =
    GLTextureImageBackingFactoryWithUploadTest;

TEST_F(GLTextureImageBackingFactoryTest, InvalidFormat) {
  auto format = viz::SinglePlaneFormat::kBGR_565;
  gfx::Size size(256, 256);
  // Note: The specific usage doesn't matter here as long as it's supported by
  // GLTextureImageBacking.
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;
  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_FALSE(supported);
}

// Y210 has no SkColorType at the image size: its GL format is the half-width
// R16G16B16A16 view of a packed 4:2:2 D3D texture, which a texture allocated
// at the image size can't represent.
TEST_F(GLTextureImageBackingFactoryTest, Y210Unsupported) {
  auto format = viz::SinglePlaneFormat::kY210;
  gfx::Size size(256, 256);
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;
  EXPECT_FALSE(backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {}));

  std::vector<uint8_t> initial_data(
      format.MaybeEstimatedSizeInBytes(size).value());
  EXPECT_FALSE(backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, initial_data));
}

TEST_F(GLTextureImageBackingFactoryTest, InvalidUsageWithANGLEMetal) {
  auto format = viz::SinglePlaneFormat::kRGBA_8888;
  gfx::Size size(256, 256);

  for (gpu::SharedImageUsageSet metal_invalid_usage :
       {SHARED_IMAGE_USAGE_DISPLAY_READ, SHARED_IMAGE_USAGE_GLES2_READ,
        SHARED_IMAGE_USAGE_GLES2_WRITE}) {
    bool supported = backing_factory_->CanCreateSharedImage(
        metal_invalid_usage, format, size, /*thread_safe=*/false,
        gfx::EMPTY_BUFFER, GrContextType::kGL, {});
    EXPECT_TRUE(supported) << CreateLabelForSharedImageUsage(
        metal_invalid_usage);

    backing_factory()->ForceSetUsingANGLEMetalForTesting(true);
    backing_factory()->EnableSupportForAllMetalUsagesForTesting(false);

    supported = backing_factory_->CanCreateSharedImage(
        metal_invalid_usage, format, size, /*thread_safe=*/false,
        gfx::EMPTY_BUFFER, GrContextType::kGL, {});
    EXPECT_FALSE(supported)
        << CreateLabelForSharedImageUsage(metal_invalid_usage);

    backing_factory()->ForceSetUsingANGLEMetalForTesting(false);
    backing_factory()->EnableSupportForAllMetalUsagesForTesting(true);
  }
}

// Tests that GLTextureImageBackingFactory will not create SharedImages with
// Skia usages when Skia is using Graphite (as in that case Skia is not
// necessarily using GL).
TEST_F(GLTextureImageBackingFactoryTest, InvalidUsageWithGraphite) {
  auto format = viz::SinglePlaneFormat::kRGBA_8888;
  gfx::Size size(256, 256);

  for (gpu::SharedImageUsageSet graphite_invalid_usage :
       {SHARED_IMAGE_USAGE_DISPLAY_READ, SHARED_IMAGE_USAGE_DISPLAY_WRITE,
        SHARED_IMAGE_USAGE_RASTER_READ, SHARED_IMAGE_USAGE_RASTER_WRITE}) {
    bool supported = backing_factory_->CanCreateSharedImage(
        graphite_invalid_usage, format, size, /*thread_safe=*/false,
        gfx::EMPTY_BUFFER, GrContextType::kGL, {});
    EXPECT_TRUE(supported) << CreateLabelForSharedImageUsage(
        graphite_invalid_usage);

    supported = backing_factory_->CanCreateSharedImage(
        graphite_invalid_usage, format, size, /*thread_safe=*/false,
        gfx::EMPTY_BUFFER, GrContextType::kGraphiteDawn, {});
    if (gl::GetGLImplementation() == gl::kGLImplementationEGLANGLE &&
        gl::GetANGLEImplementation() == gl::ANGLEImplementation::kOpenGL) {
      EXPECT_TRUE(supported)
          << CreateLabelForSharedImageUsage(graphite_invalid_usage);
    } else {
      EXPECT_FALSE(supported)
          << CreateLabelForSharedImageUsage(graphite_invalid_usage);
    }

    supported = backing_factory_->CanCreateSharedImage(
        graphite_invalid_usage, format, size, /*thread_safe=*/false,
        gfx::EMPTY_BUFFER, GrContextType::kVulkan, {});
    EXPECT_FALSE(supported)
        << CreateLabelForSharedImageUsage(graphite_invalid_usage);
  }
}

// Ensures that GLTextureImageBacking registers it's estimated size
// with memory tracker.
TEST_F(GLTextureImageBackingFactoryTest, EstimatedSize) {
  auto format = viz::SinglePlaneFormat::kRGBA_8888;
  auto mailbox = Mailbox::Generate();
  gfx::Size size(256, 256);
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  SkAlphaType alpha_type = kPremul_SkAlphaType;
  gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  // Note: The specific usage doesn't matter here as long as it's supported by
  // GLTextureImageBacking.
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  ASSERT_TRUE(supported);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  size_t backing_estimated_size = backing->GetEstimatedSize();
  EXPECT_GT(backing_estimated_size, 0u);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);
  EXPECT_EQ(backing_estimated_size, memory_type_tracker_.GetMemRepresented());

  shared_image.reset();
}

// Ensures that the various conversion functions used w/ TexStorage2D match
// their TexImage2D equivalents, allowing us to minimize the amount of parallel
// data tracked in the GLTextureImageBackingFactory.
TEST_F(GLTextureImageBackingFactoryTest, TexImageTexStorageEquivalence) {
  scoped_refptr<gles2::FeatureInfo> feature_info =
      new gles2::FeatureInfo(GpuDriverBugWorkarounds(), GpuFeatureInfo());
  feature_info->Initialize(ContextType::CONTEXT_TYPE_OPENGLES2,
                           use_passthrough(), gles2::DisallowedFeatures());
  const gles2::Validators* validators = feature_info->validators();

  for (auto format : viz::SinglePlaneFormat::kAll) {
    if (format == viz::SinglePlaneFormat::kBGR_565 || format.IsCompressed()) {
      continue;
    }

    GLFormatCaps caps(feature_info.get());
    GLFormatDesc format_desc = caps.ToGLFormatDesc(format, /*plane_index=*/0);
    int storage_format = format_desc.storage_internal_format;
    int image_gl_format = format_desc.data_format;
    int storage_gl_format =
        gles2::TextureManager::ExtractFormatFromStorageFormat(storage_format);
    EXPECT_EQ(image_gl_format, storage_gl_format);

    int image_gl_type = format_desc.data_type;
    int storage_gl_type =
        gles2::TextureManager::ExtractTypeFromStorageFormat(storage_format);

    // Ignore the HALF_FLOAT / HALF_FLOAT_OES discrepancy for now.
    // TODO(ericrk): Figure out if we need additional action to support
    // HALF_FLOAT.
    if (!(image_gl_type == GL_HALF_FLOAT_OES &&
          storage_gl_type == GL_HALF_FLOAT)) {
      EXPECT_EQ(image_gl_type, storage_gl_type);
    }

    // Confirm that we support TexStorage2D iff we support TexImage2D:
    int image_internal_format = format_desc.image_internal_format;
    bool supports_tex_image =
        validators->texture_internal_format.IsValid(image_internal_format) &&
        validators->texture_format.IsValid(image_gl_format) &&
        validators->pixel_type.IsValid(image_gl_type);
    bool supports_tex_storage =
        validators->texture_internal_format_storage.IsValid(storage_format);
    EXPECT_EQ(supports_tex_image, supports_tex_storage) << format.ToString();
  }
}

// Verifies that when ext_texture_storage is enabled, every uncompressed
// single-plane format supported by GLTextureImageBackingFactory allocates
// texture storage via glTexStorage2DEXT rather than falling back to
// glTexImage2D.
TEST_P(GLTextureImageBackingFactoryUncompressedFormatTest, ImmutableStorage) {
  if (!context_state_->feature_info()->feature_flags().ext_texture_storage) {
    GTEST_SKIP();
  }

  viz::SharedImageFormat format = get_format();
  if (format == viz::SinglePlaneFormat::kBGR_565 || format.IsCompressed()) {
    GTEST_SKIP();
  }

  gfx::Size size(64, 64);
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;
  gpu::SharedImageUsageSet usage = {SHARED_IMAGE_USAGE_GLES2_READ,
                                    SHARED_IMAGE_USAGE_GLES2_WRITE};
  if (!backing_factory_->CanCreateSharedImage(
          usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
          GrContextType::kGL, {})) {
    GTEST_SKIP();
  }

  auto mailbox = Mailbox::Generate();
  SkAlphaType alpha_type = GetAlphaType(format);
  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing) << format.ToString();

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);
  ASSERT_TRUE(shared_image) << format.ToString();

  if (!use_passthrough()) {
    auto gl_representation =
        shared_image_representation_factory_.ProduceGLTexture(mailbox);
    ASSERT_TRUE(gl_representation) << format.ToString();
    auto* texture = gl_representation->GetTexture(/*plane_index=*/0);
    ASSERT_TRUE(texture) << format.ToString();
    EXPECT_TRUE(texture->HasImmutableStorage()) << format.ToString();
  } else {
    auto gl_representation =
        shared_image_representation_factory_.ProduceGLTexturePassthrough(
            mailbox);
    ASSERT_TRUE(gl_representation) << format.ToString();
    auto texture = gl_representation->GetTexturePassthrough(/*plane_index=*/0);
    ASSERT_TRUE(texture) << format.ToString();

    gl::GLApi* api = gl::g_current_gl_context;
    const GLenum target = texture->target();
    gl::ScopedRestoreTexture scoped_restore(api, target, texture->service_id());

    GLint immutable_format = GL_FALSE;
    api->glGetTexParameterivFn(target, GL_TEXTURE_IMMUTABLE_FORMAT,
                               &immutable_format);
    EXPECT_EQ(immutable_format, GL_TRUE) << format.ToString();
  }
}

TEST_P(GLTextureImageBackingFactoryWithFormatTest, IsSupported) {
  auto format = get_format();
  gfx::Size size(256, 256);
  // Note: The specific usage doesn't matter here as long as it's supported by
  // GLTextureImageBacking.
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_EQ(IsFormatSupport(format), supported);
}

TEST_P(GLTextureImageBackingFactoryWithFormatTest, Basic) {
  viz::SharedImageFormat format = get_format();
  if (!IsFormatSupport(format)) {
    GTEST_SKIP();
  }

#if BUILDFLAG(IS_IOS)
  if (format == viz::SinglePlaneFormat::kBGRA_1010102) {
    // Just like Mac, producing SkSurface for BGRA_1010102 fails on iOS
    // (crbug.com/1100975)
    GTEST_SKIP();
  }
#endif  // BUILDFLAG(IS_IOS)

  EXPECT_CALL(progress_reporter_, ReportProgress).Times(AtLeast(1));
  auto mailbox = Mailbox::Generate();
  gfx::Size size(256, 256);
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  SkAlphaType alpha_type = GetAlphaType(format);
  SharedImageUsageSet usage = {SHARED_IMAGE_USAGE_GLES2_READ,
                               SHARED_IMAGE_USAGE_RASTER_READ,
                               SHARED_IMAGE_USAGE_RASTER_WRITE};
  gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  ASSERT_TRUE(supported);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  // Check clearing.
  if (!backing->IsCleared()) {
    backing->SetCleared();
    EXPECT_TRUE(backing->IsCleared());
  }

  // First, validate via a GLTextureImageRepresentation.
  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);
  EXPECT_TRUE(shared_image);
  GLenum expected_target = GL_TEXTURE_2D;
  if (!use_passthrough()) {
    auto gl_representation =
        shared_image_representation_factory_.ProduceGLTexture(mailbox);
    EXPECT_TRUE(gl_representation);
    auto* texture = gl_representation->GetTexture(/*plane_index=*/0);
    EXPECT_TRUE(texture->service_id());
    EXPECT_EQ(expected_target, texture->target());
    EXPECT_EQ(size, gl_representation->size());
    EXPECT_EQ(format, gl_representation->format());
    EXPECT_EQ(color_space, gl_representation->color_space());
    EXPECT_EQ(usage, gl_representation->usage());
    gl_representation.reset();
  }

  // Next, validate a GLTexturePassthroughImageRepresentation.
  if (use_passthrough()) {
    auto gl_representation =
        shared_image_representation_factory_.ProduceGLTexturePassthrough(
            mailbox);
    EXPECT_TRUE(gl_representation);
    auto texture = gl_representation->GetTexturePassthrough(/*plane_index=*/0);
    EXPECT_TRUE(texture->service_id());
    EXPECT_EQ(expected_target, texture->target());
    EXPECT_EQ(size, gl_representation->size());
    EXPECT_EQ(format, gl_representation->format());
    EXPECT_EQ(color_space, gl_representation->color_space());
    EXPECT_EQ(usage, gl_representation->usage());
    gl_representation.reset();
  }

  // Finally, validate a SkiaImageRepresentation.
  auto skia_representation = shared_image_representation_factory_.ProduceSkia(
      mailbox, context_state_.get());
  EXPECT_TRUE(skia_representation);
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  std::unique_ptr<SkiaImageRepresentation::ScopedWriteAccess>
      scoped_write_access;
  scoped_write_access = skia_representation->BeginScopedWriteAccess(
      &begin_semaphores, &end_semaphores,
      SharedImageRepresentation::AllowUnclearedAccess::kYes);
  // We use |supports_ar30_| and |supports_ab30_| to detect RGB10A2/BGR10A2
  // support. It's possible Skia might support these formats even if the Chrome
  // feature flags are false. We just check here that the feature flags don't
  // allow Chrome to do something that Skia doesn't support.
  if ((format != viz::SinglePlaneFormat::kBGRA_1010102 || supports_ar30_) &&
      (format != viz::SinglePlaneFormat::kRGBA_1010102 || supports_ab30_)) {
    ASSERT_TRUE(scoped_write_access);
    auto* surface = scoped_write_access->surface(/*plane_index=*/0);
    ASSERT_TRUE(surface);
    EXPECT_EQ(size.width(), surface->width());
    EXPECT_EQ(size.height(), surface->height());
  }
  EXPECT_TRUE(begin_semaphores.empty());
  EXPECT_TRUE(end_semaphores.empty());
  scoped_write_access.reset();

  std::unique_ptr<SkiaImageRepresentation::ScopedReadAccess> scoped_read_access;
  scoped_read_access = skia_representation->BeginScopedReadAccess(
      &begin_semaphores, &end_semaphores);
  auto* promise_texture =
      scoped_read_access->promise_image_texture(/*plane_index=*/0);
  EXPECT_TRUE(promise_texture);
  EXPECT_TRUE(begin_semaphores.empty());
  EXPECT_TRUE(end_semaphores.empty());
  GrBackendTexture backend_texture = promise_texture->backendTexture();
  EXPECT_TRUE(backend_texture.isValid());
  EXPECT_EQ(size.width(), backend_texture.width());
  EXPECT_EQ(size.height(), backend_texture.height());
  scoped_read_access.reset();
  skia_representation.reset();

  shared_image.reset();
}

TEST_P(GLTextureImageBackingFactoryWithFormatTest, InvalidSize) {
  viz::SharedImageFormat format = get_format();
  if (!IsFormatSupport(format)) {
    GTEST_SKIP();
  }

  gfx::Size size(0, 0);
  // Note: The specific usage doesn't matter here as long as it's supported by
  // GLTextureImageBacking.
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;
  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_FALSE(supported);

  size = gfx::Size(INT_MAX, INT_MAX);
  supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_FALSE(supported);
}

TEST_P(GLTextureImageBackingFactoryInitialDataTest, InitialData) {
  viz::SharedImageFormat format = get_format();
  if (!IsFormatSupport(format)) {
    GTEST_SKIP();
  }

  auto mailbox = Mailbox::Generate();
  gfx::Size size(256, 256);
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  SkAlphaType alpha_type = GetAlphaType(format);
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;
  size_t required_size = format.MaybeEstimatedSizeInBytes(size).value();
  std::vector<uint8_t> initial_data(required_size);

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, initial_data);
  ASSERT_TRUE(supported);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      /*is_thread_safe=*/false, initial_data);
  ASSERT_TRUE(backing);
  EXPECT_TRUE(backing->IsCleared());

  // Validate via a GLTextureImageRepresentation(Passthrough).
  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);
  EXPECT_TRUE(shared_image);
  GLenum expected_target = GL_TEXTURE_2D;
  if (!use_passthrough()) {
    auto gl_representation =
        shared_image_representation_factory_.ProduceGLTexture(mailbox);
    EXPECT_TRUE(gl_representation);
    EXPECT_TRUE(gl_representation->GetTexture()->service_id());
    EXPECT_EQ(expected_target, gl_representation->GetTexture()->target());
    EXPECT_EQ(size, gl_representation->size());
    EXPECT_EQ(format, gl_representation->format());
    EXPECT_EQ(color_space, gl_representation->color_space());
    EXPECT_EQ(usage, gl_representation->usage());
    gl_representation.reset();
  } else {
    auto gl_representation =
        shared_image_representation_factory_.ProduceGLTexturePassthrough(
            mailbox);
    EXPECT_TRUE(gl_representation);
    EXPECT_TRUE(gl_representation->GetTexturePassthrough()->service_id());
    EXPECT_EQ(expected_target,
              gl_representation->GetTexturePassthrough()->target());
    EXPECT_EQ(size, gl_representation->size());
    EXPECT_EQ(format, gl_representation->format());
    EXPECT_EQ(color_space, gl_representation->color_space());
    EXPECT_EQ(usage, gl_representation->usage());
    gl_representation.reset();
  }
}

TEST_P(GLTextureImageBackingFactoryInitialDataTest, InitialDataWrongSize) {
  viz::SharedImageFormat format = get_format();
  if (!IsFormatSupport(format)) {
    GTEST_SKIP();
  }

  gfx::Size size(256, 256);
  // Note: The specific usage doesn't matter here as long as it's supported by
  // GLTextureImageBacking.
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_GLES2_READ;
  size_t required_size = format.MaybeEstimatedSizeInBytes(size).value();
  std::vector<uint8_t> initial_data_small(required_size / 2);
  std::vector<uint8_t> initial_data_large(required_size * 2);
  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size,
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      initial_data_small);
  EXPECT_FALSE(supported);
  supported = backing_factory_->CanCreateSharedImage(
      usage, format, size,
      /*thread_safe=*/false, gfx::EMPTY_BUFFER, GrContextType::kGL,
      initial_data_large);
  EXPECT_FALSE(supported);
}

TEST_F(GLTextureImageBackingFactoryWithUploadTest, InvalidUsageWithANGLEMetal) {
  auto format = viz::SinglePlaneFormat::kRGBA_8888;
  gfx::Size size(256, 256);

  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_DISPLAY_READ;

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_TRUE(supported);

  backing_factory()->ForceSetUsingANGLEMetalForTesting(true);
  backing_factory()->EnableSupportForAllMetalUsagesForTesting(false);

  supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  EXPECT_FALSE(supported);
}

TEST_P(GLTextureImageBackingFactoryWithUploadTest, UploadFromMemory) {
  viz::SharedImageFormat format = get_format();
  if (!IsFormatSupport(format)) {
    GTEST_SKIP();
  }

  auto mailbox = Mailbox::Generate();
  gfx::Size size(9, 9);
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  SkAlphaType alpha_type = GetAlphaType(format);
  gpu::SharedImageUsageSet usage = SHARED_IMAGE_USAGE_CPU_UPLOAD;
  gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  ASSERT_TRUE(supported);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  // Upload from bitmap with expected stride.
  {
    std::vector<SkBitmap> bitmaps =
        AllocateRedBitmaps(format, size, /*added_stride=*/0);
    EXPECT_TRUE(backing->UploadFromMemory(GetSkPixmaps(bitmaps)));
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
  }

  // Upload from bitmap with larger than expected stride.
  {
    std::vector<SkBitmap> bitmaps =
        AllocateRedBitmaps(format, size, /*added_stride=*/25);
    EXPECT_TRUE(backing->UploadFromMemory(GetSkPixmaps(bitmaps)));
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
  }
}

TEST_P(GLTextureImageBackingFactoryWithReadbackTest, ReadbackToMemory) {
  viz::SharedImageFormat format = get_format();

  if (!IsFormatSupport(format)) {
    GTEST_SKIP();
  }

  auto mailbox = Mailbox::Generate();
  gfx::Size size(9, 9);
  auto color_space = gfx::ColorSpace::CreateSRGB();
  GrSurfaceOrigin surface_origin = kTopLeft_GrSurfaceOrigin;
  SkAlphaType alpha_type = GetAlphaType(format);
  gpu::SharedImageUsageSet usage =
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_CPU_UPLOAD;
  gpu::SurfaceHandle surface_handle = gpu::kNullSurfaceHandle;

  bool supported = backing_factory_->CanCreateSharedImage(
      usage, format, size, /*thread_safe=*/false, gfx::EMPTY_BUFFER,
      GrContextType::kGL, {});
  ASSERT_TRUE(supported);

  auto backing = backing_factory_->CreateSharedImage(
      mailbox,
      {format, size, color_space, surface_origin, alpha_type, usage,
       "TestLabel"},
      surface_handle, /*is_thread_safe=*/false);
  ASSERT_TRUE(backing);

  std::vector<SkBitmap> src_bitmaps =
      AllocateRedBitmaps(format, size, /*added_stride=*/0);

  // Upload from bitmap with expected stride.
  ASSERT_TRUE(backing->UploadFromMemory(GetSkPixmaps(src_bitmaps)));
  EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));

  const int num_planes = format.NumberOfPlanes();

  {
    // Do readback into bitmap with same stride and validate pixels match what
    // was uploaded.
    std::vector<SkBitmap> readback_bitmaps(num_planes);
    for (int plane = 0; plane < num_planes; ++plane) {
      auto& info = src_bitmaps[plane].info();
      size_t stride = info.minRowBytes();
      readback_bitmaps[plane].allocPixels(info, stride);
    }

    std::vector<SkPixmap> pixmaps = GetSkPixmaps(readback_bitmaps);
    ASSERT_TRUE(backing->ReadbackToMemory(pixmaps));
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));

    for (int plane = 0; plane < num_planes; ++plane) {
      EXPECT_TRUE(cc::MatchesBitmap(readback_bitmaps[plane], src_bitmaps[plane],
                                    cc::ExactPixelComparator()))
          << "plane_index=" << plane;
    }
  }

  {
    // Do readback into a bitmap with larger than required stride and validate
    // pixels match what was uploaded.
    std::vector<SkBitmap> readback_bitmaps(num_planes);
    for (int plane = 0; plane < num_planes; ++plane) {
      auto& info = src_bitmaps[plane].info();
      size_t stride = info.minRowBytes() + 25 * info.bytesPerPixel();
      readback_bitmaps[plane].allocPixels(info, stride);
    }

    std::vector<SkPixmap> pixmaps = GetSkPixmaps(readback_bitmaps);
    ASSERT_TRUE(backing->ReadbackToMemory(pixmaps));
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));

    for (int plane = 0; plane < num_planes; ++plane) {
      EXPECT_TRUE(cc::MatchesBitmap(readback_bitmaps[plane], src_bitmaps[plane],
                                    cc::ExactPixelComparator()))
          << "plane_index=" << plane;
    }
  }
}

std::string TestParamToString(
    const testing::TestParamInfo<viz::SharedImageFormat>& param_info) {
  return param_info.param.ToTestParamString();
}

const auto kInitialDataFormats =
    ::testing::Values(viz::SinglePlaneFormat::kRGBA_8888,
                      viz::SinglePlaneFormat::kBGRA_8888,
                      viz::SinglePlaneFormat::kRGBA_4444,
                      viz::SinglePlaneFormat::kR_8,
                      viz::SinglePlaneFormat::kBGRA_1010102,
                      viz::SinglePlaneFormat::kRGBA_1010102);

INSTANTIATE_TEST_SUITE_P(,
                         GLTextureImageBackingFactoryInitialDataTest,
                         kInitialDataFormats,
                         TestParamToString);

const auto kSharedImageFormats =
    ::testing::Values(viz::SinglePlaneFormat::kRGBA_8888,
                      viz::SinglePlaneFormat::kBGRA_8888,
                      viz::SinglePlaneFormat::kRGBA_4444,
                      viz::SinglePlaneFormat::kR_8,
                      viz::SinglePlaneFormat::kBGRA_1010102,
                      viz::SinglePlaneFormat::kRGBA_1010102,
                      viz::SinglePlaneFormat::kRGBX_8888,
                      viz::SinglePlaneFormat::kBGRX_8888,
                      viz::SinglePlaneFormat::kRGBA_F16,
                      viz::MultiPlaneFormat::kNV12,
                      viz::MultiPlaneFormat::kYV12,
                      viz::MultiPlaneFormat::kI420);

INSTANTIATE_TEST_SUITE_P(,
                         GLTextureImageBackingFactoryWithFormatTest,
                         kSharedImageFormats,
                         TestParamToString);
INSTANTIATE_TEST_SUITE_P(,
                         GLTextureImageBackingFactoryWithUploadTest,
                         kSharedImageFormats,
                         TestParamToString);

const auto kReadbackFormats =
    ::testing::Values(viz::SinglePlaneFormat::kRGBA_8888,
                      viz::SinglePlaneFormat::kBGRA_8888,
                      viz::SinglePlaneFormat::kR_8,
                      viz::SinglePlaneFormat::kRGBX_8888,
                      viz::SinglePlaneFormat::kBGRX_8888,
                      viz::MultiPlaneFormat::kNV12,
                      viz::MultiPlaneFormat::kYV12,
                      viz::MultiPlaneFormat::kI420);

INSTANTIATE_TEST_SUITE_P(,
                         GLTextureImageBackingFactoryWithReadbackTest,
                         kReadbackFormats,
                         TestParamToString);

INSTANTIATE_TEST_SUITE_P(,
                         GLTextureImageBackingFactoryUncompressedFormatTest,
                         ::testing::ValuesIn(viz::SinglePlaneFormat::kAll),
                         TestParamToString);

#if BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
class GLTextureImageBackingFactoryDawnTest
    : public GLTextureImageBackingFactoryTestBase {
 protected:
  static constexpr wgpu::FeatureName kRequiredFeatures[] = {
      wgpu::FeatureName::DawnInternalUsages,
      wgpu::FeatureName::ANGLETextureSharing,
  };

  gl::GLContextAttribs GetGLContextAttribs() const override {
    gl::GLContextAttribs attribs;
    attribs.global_texture_share_group = true;
    return attribs;
  }

  void SetUp() override {
    gl::GLDisplayEGL* egl_display = gl::GetDefaultDisplayEGL();
    if (!egl_display ||
        !egl_display->ext->b_EGL_ANGLE_display_texture_share_group) {
      GTEST_SKIP() << "EGL_ANGLE_display_texture_share_group not supported";
    }

    GLTextureImageBackingFactoryTestBase::SetUp();
  }

  std::unique_ptr<SharedImageRepresentationFactoryRef> CreateSharedImage(
      SharedImageUsageSet usage,
      const gfx::Size& size = gfx::Size(4, 4),
      viz::SharedImageFormat format = viz::SinglePlaneFormat::kRGBA_8888,
      const gfx::ColorSpace& color_space = gfx::ColorSpace::CreateSRGB()) {
    auto backing = backing_factory_->CreateSharedImage(
        Mailbox::Generate(),
        {format, size, color_space, kTopLeft_GrSurfaceOrigin,
         kPremul_SkAlphaType, usage, "TestLabel"},
        kNullSurfaceHandle, /*is_thread_safe=*/false);
    if (!backing) {
      return nullptr;
    }
    return shared_image_manager_.Register(std::move(backing),
                                          &memory_type_tracker_);
  }

  wgpu::Device CreateDawnOpenGLESDevice() {
    gl::GLDisplayEGL* egl_display = gl::GetDefaultDisplayEGL();
    if (!egl_display) {
      return nullptr;
    }

    dawn::native::Instance instance;
    wgpu::RequestAdapterOptions adapter_options;
    adapter_options.backendType = wgpu::BackendType::OpenGLES;
    adapter_options.featureLevel = wgpu::FeatureLevel::Compatibility;
    dawn::native::opengl::RequestAdapterOptionsGetGLProc get_gl_proc = {};
    get_gl_proc.getProc = gl::GetGLProcAddress;
    get_gl_proc.display = egl_display->GetDisplay();
    adapter_options.nextInChain = &get_gl_proc;
    std::vector<dawn::native::Adapter> adapters =
        instance.EnumerateAdapters(&adapter_options);
    if (adapters.empty()) {
      return nullptr;
    }

    wgpu::Adapter adapter(adapters[0].Get());
    if (!adapter.HasFeature(wgpu::FeatureName::ANGLETextureSharing)) {
      return nullptr;
    }

    wgpu::DeviceDescriptor device_descriptor;
    device_descriptor.requiredFeatureCount = std::size(kRequiredFeatures);
    device_descriptor.requiredFeatures = kRequiredFeatures;
    wgpu::Device device =
        wgpu::Device::Acquire(adapters[0].CreateDevice(&device_descriptor));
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
        mailbox, context_state_.get());
    ASSERT_TRUE(skia_representation);
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    EXPECT_FALSE(skia_representation->BeginScopedReadAccess(&begin_semaphores,
                                                            &end_semaphores));
  }
};

// Regression test for crbug.com/583618355: queue.WriteTexture() sets Dawn's
// subresource initialized bit eagerly while deferring the GL upload. Destroying
// the device before EndAccess() drops the upload and must leave an
// uninitialized SharedImage uncleared.
TEST_F(GLTextureImageBackingFactoryDawnTest,
       DawnWriteTextureDestroyBeforeEndAccess_LeavesUncleared) {
  wgpu::Device device = CreateDawnOpenGLESDevice();
  if (!device) {
    GTEST_SKIP() << "Failed to create Dawn OpenGLES device";
  }

  const gfx::Size size(4, 4);
  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      CreateSharedImage(SHARED_IMAGE_USAGE_WEBGPU_READ |
                            SHARED_IMAGE_USAGE_WEBGPU_WRITE |
                            SHARED_IMAGE_USAGE_RASTER_READ,
                        size);
  ASSERT_TRUE(shared_image);
  ASSERT_FALSE(shared_image->IsCleared());

  auto dawn_representation = shared_image_representation_factory_.ProduceDawn(
      shared_image->mailbox(), device, wgpu::BackendType::OpenGLES, {},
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

  EXPECT_FALSE(shared_image->IsCleared());
  ExpectSkiaReadRejected(shared_image->mailbox());
}
#endif  // BUILDFLAG(USE_DAWN) && BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)

}  // anonymous namespace
}  // namespace gpu
