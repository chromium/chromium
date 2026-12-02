// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/headless/headless_gl_egl_utility.h"

#include <algorithm>

// From ANGLE's egl/eglext.h. Follows the same approach as in
// ui/ozone/platform/wayland/gpu/wayland_gl_egl_utility.cc.
#ifndef EGL_ANGLE_platform_angle
#define EGL_ANGLE_platform_angle 1
#define EGL_PLATFORM_ANGLE_NATIVE_PLATFORM_TYPE_ANGLE 0x348F
#define EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE 0x3209
#endif

#ifndef EGL_KHR_platform_gbm
#define EGL_KHR_platform_gbm 1
#define EGL_PLATFORM_GBM_KHR 0x31D7
#endif

#ifndef EGL_ANGLE_platform_angle_device_type_egl_angle
#define EGL_ANGLE_platform_angle_device_type_egl_angle
#define EGL_PLATFORM_ANGLE_DEVICE_TYPE_EGL_ANGLE 0x348E
#endif

#ifndef EGL_ANGLE_platform_angle_opengl
#define EGL_ANGLE_platform_angle_opengl 1
#define EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE 0x320D
#define EGL_PLATFORM_ANGLE_TYPE_OPENGLES_ANGLE 0x320E
#endif

namespace ui {

HeadlessGLEGLUtility::HeadlessGLEGLUtility() = default;

HeadlessGLEGLUtility::~HeadlessGLEGLUtility() = default;

void HeadlessGLEGLUtility::GetAdditionalEGLAttributes(
    EGLenum platform_type,
    std::vector<EGLAttrib>* display_attributes) {
  if (platform_type == EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE ||
      platform_type == EGL_PLATFORM_ANGLE_TYPE_OPENGLES_ANGLE) {
    display_attributes->push_back(
        EGL_PLATFORM_ANGLE_NATIVE_PLATFORM_TYPE_ANGLE);
    display_attributes->push_back(EGL_PLATFORM_GBM_KHR);
    if (!std::ranges::contains(*display_attributes,
                               EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE)) {
      display_attributes->push_back(EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE);
      display_attributes->push_back(EGL_PLATFORM_ANGLE_DEVICE_TYPE_EGL_ANGLE);
    }
  }
}

void HeadlessGLEGLUtility::ChooseEGLAlphaAndBufferSize(EGLint* alpha_size,
                                                       EGLint* buffer_size) {}

}  // namespace ui
