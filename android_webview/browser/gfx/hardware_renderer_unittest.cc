// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/gfx/hardware_renderer.h"

#include "android_webview/browser/gfx/aw_gl_surface.h"
#include "base/memory/scoped_refptr.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/gl_surface_egl.h"

namespace android_webview {
namespace {

class FakeAwGLSurface : public AwGLSurface {
 public:
  explicit FakeAwGLSurface(bool drawing_to_fbo)
      : AwGLSurface(gl::GLSurfaceEGL::GetGLDisplayEGL(), /*is_angle=*/false),
        drawing_to_fbo_(drawing_to_fbo) {}

  bool IsDrawingToFBO() override { return drawing_to_fbo_; }

 protected:
  ~FakeAwGLSurface() override = default;

 private:
  const bool drawing_to_fbo_;
};

TEST(HardwareRendererTest, CanUseOverlaysWithNullGlSurface) {
  EXPECT_TRUE(
      HardwareRenderer::CanUseOverlays(OverlaysParams::Mode::Enabled, nullptr));
  EXPECT_FALSE(HardwareRenderer::CanUseOverlays(OverlaysParams::Mode::Disabled,
                                                nullptr));
}

TEST(HardwareRendererTest, CanUseOverlaysWithGlSurface) {
  auto non_fbo_surface =
      base::MakeRefCounted<FakeAwGLSurface>(/*drawing_to_fbo=*/false);
  auto fbo_surface =
      base::MakeRefCounted<FakeAwGLSurface>(/*drawing_to_fbo=*/true);

  EXPECT_TRUE(HardwareRenderer::CanUseOverlays(OverlaysParams::Mode::Enabled,
                                               non_fbo_surface.get()));
  EXPECT_FALSE(HardwareRenderer::CanUseOverlays(OverlaysParams::Mode::Enabled,
                                                fbo_surface.get()));
  EXPECT_FALSE(HardwareRenderer::CanUseOverlays(OverlaysParams::Mode::Disabled,
                                                non_fbo_surface.get()));
}

}  // namespace
}  // namespace android_webview
