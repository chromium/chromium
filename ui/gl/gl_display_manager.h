// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GL_GL_DISPLAY_MANAGER_H_
#define UI_GL_GL_DISPLAY_MANAGER_H_

#include <stdint.h>

#include <map>
#include <memory>
#include <vector>

#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_export.h"
#include "ui/gl/gpu_preference.h"

namespace gl {

class GL_EXPORT GLDisplayManager {
 public:
  // Getter for the singleton.
  static GLDisplayManager* GetInstance();

  GLDisplayManager(const GLDisplayManager&) = delete;
  GLDisplayManager& operator=(const GLDisplayManager&) = delete;

  // This should be called before calling GetDisplay(GpuPreference).
  // Otherwise kDefault GPU will be mapped to 0 instead of a valid
  // system_device_id.
  void SetGpuPreference(GpuPreference preference, uint64_t system_device_id);

  // This should be called if display creation is failed on the specified
  // system_device_id display. This way, we will no longer attempt to use this
  // display, but instead use the default display.
  void RemoveGpuPreference(GpuPreference preference);

  uint64_t GetSystemDeviceId(GpuPreference preference);

  bool IsEmpty();

  void OverrideEGLDualGPURenderingSupportForTests(bool value);

  bool SupportsEGLDualGPURendering();

  GLDisplayEGL* GetDisplay(GpuPreference preference,
                           gl::DisplayKey display_key);

  GLDisplayEGL* GetDisplay(GpuPreference preference);

  GLDisplayEGL* GetDisplay(void* platform_display);

 private:
  friend class base::NoDestructor<GLDisplayManager>;
  friend class GLDisplayManagerTest;

  // Don't delete these functions for testing purpose.
  // Each test constructs a scoped GLDisplayManager directly.
  GLDisplayManager();
  ~GLDisplayManager();

  GLDisplayEGL* GetDisplay(uint64_t system_device_id,
                           gl::DisplayKey display_key);

  mutable base::Lock lock_;
  std::vector<std::unique_ptr<GLDisplayEGL>> displays_ GUARDED_BY(lock_);

  std::map<GpuPreference, uint64_t> gpu_preference_map_;

  bool override_egl_dual_gpu_rendering_support_for_tests_ = false;
};

}  // namespace gl

#endif  // UI_GL_GL_DISPLAY_MANAGER_H_
