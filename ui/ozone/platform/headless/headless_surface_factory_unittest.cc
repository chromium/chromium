// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/headless/headless_surface_factory.h"

#include <optional>

#include "base/files/file_path.h"
#include "base/test/scoped_command_line.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/buffer_types.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_pixmap.h"
#include "ui/gl/angle_implementation.h"
#include "ui/gl/gl_implementation.h"
#include "ui/ozone/platform/headless/buildflags.h"
#include "ui/ozone/public/ozone_switches.h"

namespace ui {
namespace {

TEST(HeadlessSurfaceFactoryTest, DefaultPathDoesNotInitializeGbm) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kRenderNodeOverride);

  HeadlessSurfaceFactory factory{base::FilePath()};
#if BUILDFLAG(USE_HEADLESS_GBM)
  EXPECT_FALSE(factory.InitializeGbm());
#endif
  EXPECT_FALSE(factory.SupportsNativePixmaps());
  EXPECT_EQ(factory.GetGLOzone(
                gl::GLImplementationParts(gl::ANGLEImplementation::kOpenGL)),
            factory.GetGLOzone(gl::GLImplementationParts(
                gl::ANGLEImplementation::kSwiftShader)));

  scoped_refptr<gfx::NativePixmap> pixmap = factory.CreateNativePixmap(
      gfx::kNullAcceleratedWidget, /*device_queue=*/nullptr, gfx::Size(16, 16),
      viz::SinglePlaneFormat::kRGBA_8888, gfx::BufferUsage::SCANOUT,
      /*framebuffer_size=*/std::nullopt);
  ASSERT_TRUE(pixmap);
  EXPECT_FALSE(pixmap->AreDmaBufFdsValid());
}

#if BUILDFLAG(USE_HEADLESS_GBM)
TEST(HeadlessSurfaceFactoryTest, OzoneDumpFileSkipsGbmInitialization) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kRenderNodeOverride, "/dev/dri/renderD128");

  HeadlessSurfaceFactory factory{
      base::FilePath(FILE_PATH_LITERAL("/dev/null"))};
  EXPECT_FALSE(factory.InitializeGbm());
  EXPECT_FALSE(factory.SupportsNativePixmaps());
}

TEST(HeadlessSurfaceFactoryTest,
     InvalidRenderNodeOverrideFallsBackToTestPixmap) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kRenderNodeOverride, "/nonexistent/renderD999");

  HeadlessSurfaceFactory factory{base::FilePath()};
  EXPECT_FALSE(factory.InitializeGbm());
  EXPECT_FALSE(factory.SupportsNativePixmaps());

  scoped_refptr<gfx::NativePixmap> pixmap = factory.CreateNativePixmap(
      gfx::kNullAcceleratedWidget, /*device_queue=*/nullptr, gfx::Size(16, 16),
      viz::SinglePlaneFormat::kRGBA_8888, gfx::BufferUsage::SCANOUT,
      /*framebuffer_size=*/std::nullopt);
  ASSERT_TRUE(pixmap);
  EXPECT_FALSE(pixmap->AreDmaBufFdsValid());
}
#endif  // BUILDFLAG(USE_HEADLESS_GBM)

}  // namespace
}  // namespace ui
