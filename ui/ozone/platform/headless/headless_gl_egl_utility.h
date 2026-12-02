// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_HEADLESS_HEADLESS_GL_EGL_UTILITY_H_
#define UI_OZONE_PLATFORM_HEADLESS_HEADLESS_GL_EGL_UTILITY_H_

#include <vector>

#include "ui/ozone/public/platform_gl_egl_utility.h"

namespace ui {

// Supplies EGL_PLATFORM_GBM_KHR display attributes for ANGLE OpenGL/OpenGLES
// when headless Ozone is initialized with a DRM render node.
class HeadlessGLEGLUtility : public PlatformGLEGLUtility {
 public:
  HeadlessGLEGLUtility();
  HeadlessGLEGLUtility(const HeadlessGLEGLUtility&) = delete;
  HeadlessGLEGLUtility& operator=(const HeadlessGLEGLUtility&) = delete;
  ~HeadlessGLEGLUtility() override;

  // PlatformGLEGLUtility:
  void GetAdditionalEGLAttributes(
      EGLenum platform_type,
      std::vector<EGLAttrib>* display_attributes) override;
  void ChooseEGLAlphaAndBufferSize(EGLint* alpha_size,
                                   EGLint* buffer_size) override;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_HEADLESS_HEADLESS_GL_EGL_UTILITY_H_
