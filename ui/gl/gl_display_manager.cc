// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/gl_display_manager.h"

#include <utility>

#include "base/check.h"
#include "ui/gl/gl_switches.h"

namespace gl {

GLDisplayManager* GLDisplayManager::GetInstance() {
  static base::NoDestructor<GLDisplayManager> instance;
  return instance.get();
}

GLDisplayManager::GLDisplayManager() = default;

GLDisplayManager::~GLDisplayManager() = default;

void GLDisplayManager::SetGpuPreference(GpuPreference preference,
                                        uint64_t system_device_id) {
  CHECK(!gpu_preference_map_.contains(preference));
  gpu_preference_map_[preference] = system_device_id;
}

void GLDisplayManager::RemoveGpuPreference(GpuPreference preference) {
  uint64_t system_device_id = GetSystemDeviceId(preference);
  for (auto iter = gpu_preference_map_.begin();
       iter != gpu_preference_map_.end();) {
    if (iter->second == system_device_id && gpu_preference_map_.size() > 1) {
      iter = gpu_preference_map_.erase(iter);
    } else {
      ++iter;
    }
  }

  // Ensure that kDefault is always set if there is at least one other gpu
  // preference.
  if (!gpu_preference_map_.empty()) {
    auto iter = gpu_preference_map_.find(GpuPreference::kDefault);
    if (iter == gpu_preference_map_.end()) {
      gpu_preference_map_[GpuPreference::kDefault] =
          gpu_preference_map_.begin()->second;
    }
  }

  base::AutoLock auto_lock(lock_);
  std::erase_if(displays_, [system_device_id](const auto& display) {
    return display->system_device_id() == system_device_id;
  });
}

uint64_t GLDisplayManager::GetSystemDeviceId(GpuPreference preference) {
  uint64_t system_device_id = 0;
  auto iter = gpu_preference_map_.find(preference);
  if (!SupportsEGLDualGPURendering() ||
      (iter == gpu_preference_map_.end() &&
       preference != GpuPreference::kDefault)) {
    // If kLowPower or kHighPerformance is queried but they are not set in the
    // map, default to the kDefault GPU.
    // Also do this if EGLDualGPURendering is not enabled.
    iter = gpu_preference_map_.find(GpuPreference::kDefault);
  }
  if (iter != gpu_preference_map_.end()) {
    system_device_id = iter->second;
  }
  return system_device_id;
}

bool GLDisplayManager::IsEmpty() {
  base::AutoLock auto_lock(lock_);
  return displays_.empty();
}

void GLDisplayManager::OverrideEGLDualGPURenderingSupportForTests(bool value) {
  override_egl_dual_gpu_rendering_support_for_tests_ = value;
}

bool GLDisplayManager::SupportsEGLDualGPURendering() {
  return features::SupportsEGLDualGPURendering() ||
         override_egl_dual_gpu_rendering_support_for_tests_;
}

GLDisplayEGL* GLDisplayManager::GetDisplay(GpuPreference preference,
                                           gl::DisplayKey display_key) {
  return GetDisplay(GetSystemDeviceId(preference), display_key);
}

GLDisplayEGL* GLDisplayManager::GetDisplay(GpuPreference preference) {
  return GetDisplay(GetSystemDeviceId(preference), gl::DisplayKey::kDefault);
}

GLDisplayEGL* GLDisplayManager::GetDisplay(void* platform_display) {
  base::AutoLock auto_lock(lock_);
  for (const auto& display : displays_) {
    if (display->GetDisplay() == platform_display) {
      return display.get();
    }
  }
  return nullptr;
}

GLDisplayEGL* GLDisplayManager::GetDisplay(uint64_t system_device_id,
                                           gl::DisplayKey display_key) {
  base::AutoLock auto_lock(lock_);
  for (const auto& display : displays_) {
    if (display->system_device_id() == system_device_id &&
        display->display_key() == display_key) {
      return display.get();
    }
  }

  std::unique_ptr<GLDisplayEGL> display(
      new GLDisplayEGL(system_device_id, display_key));
  displays_.push_back(std::move(display));
  return displays_.back().get();
}

}  // namespace gl
