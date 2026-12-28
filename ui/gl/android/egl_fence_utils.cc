// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/android/egl_fence_utils.h"

#include <poll.h>

#include "base/feature_list.h"
#include "base/logging.h"
#include "base/posix/eintr_wrapper.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_fence_android_native_fence_sync.h"

namespace gl {

base::ScopedFD CreateEglFenceAndExportFd() {
  std::unique_ptr<gl::GLFenceAndroidNativeFenceSync> android_native_fence =
      gl::GLFenceAndroidNativeFenceSync::CreateForGpuFence();
  if (!android_native_fence) {
    LOG(ERROR) << "Failed to create android native fence sync object.";
    return base::ScopedFD();
  }
  gfx::GpuFenceHandle fence_handle = android_native_fence->GetGpuFenceHandle();
  if (fence_handle.is_null()) {
    LOG(ERROR) << "Gpu fence handle is null";
    return base::ScopedFD();
  }
  return fence_handle.Release();
}

bool InsertEglFenceAndWait(base::ScopedFD acquire_fence_fd) {
  if (!acquire_fence_fd.is_valid()) {
    return true;
  }

  const bool optimize =
      base::FeatureList::IsEnabled(features::kOptimizeInsertEglFenceAndWait);
  if (optimize) {
    // Skip EGL sync import and server wait when the kernel sync_file has
    // already signaled.
    struct pollfd pfd = {
        .fd = acquire_fence_fd.get(),
        .events = POLLIN,
    };
    const int poll_result = HANDLE_EINTR(poll(&pfd, 1, 0));
    if (poll_result == 1 && (pfd.revents & POLLIN) &&
        !(pfd.revents & (POLLERR | POLLNVAL))) {
      return true;
    }
  }

  int fence_fd = acquire_fence_fd.release();

  // Create attribute-value list with the fence_fd.
  EGLint attribs[] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fence_fd, EGL_NONE};

  // Create and insert the fence sync gl command using the helper class in
  // gl_fence_egl.h. This method takes the ownership of the file descriptor if
  // it succeeds.
  std::unique_ptr<gl::GLFenceEGL> egl_fence(
      optimize
          ? gl::GLFenceEGL::CreateWithoutFlush(EGL_SYNC_NATIVE_FENCE_ANDROID,
                                               attribs)
          : gl::GLFenceEGL::Create(EGL_SYNC_NATIVE_FENCE_ANDROID, attribs));

  // If above method fails to create an egl_fence, we need to close the file
  // descriptor.
  if (egl_fence == nullptr) {
    // Create a scoped FD to close fence_fd.
    base::ScopedFD temp_fd(fence_fd);
    LOG(ERROR) << " Failed to created egl fence object ";
    return false;
  }

  // Make the server wait and not the client.
  egl_fence->ServerWait();
  return true;
}

}  // namespace gl
