// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_IPC_COMMON_GPU_SURFACE_LOOKUP_H_
#define GPU_IPC_COMMON_GPU_SURFACE_LOOKUP_H_

#include <variant>

#include "gpu/ipc/common/gpu_ipc_common_export.h"
#include "gpu/ipc/common/surface_handle.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gl/android/scoped_java_surface.h"
#include "ui/gl/android/scoped_java_surface_control.h"
#include "ui/gl/surface_jni_headers/InputTransferToken_shared_jni.h"

namespace gpu {

using JavaSurfaceVariant =
    std::variant<gl::ScopedJavaSurface, gl::ScopedJavaSurfaceControl>;

struct GPU_IPC_COMMON_EXPORT SurfaceRecord {
  SurfaceRecord(
      gl::ScopedJavaSurface surface,
      bool can_be_used_with_surface_control,
      jni_zero::JavaRef<JInputTransferToken> host_input_token = nullptr);
  explicit SurfaceRecord(gl::ScopedJavaSurfaceControl surface_control);
  ~SurfaceRecord();

  SurfaceRecord(SurfaceRecord&&);
  SurfaceRecord(const SurfaceRecord&) = delete;

  JavaSurfaceVariant surface_variant;
  bool can_be_used_with_surface_control = false;
  // Host input transfer token gotten from Android Window's root surface
  // control.
  jni_zero::ScopedJavaGlobalRef<JInputTransferToken> host_input_token;
};
// This class provides an interface to look up window surface handles
// that cannot be sent through the IPC channel.
class GPU_IPC_COMMON_EXPORT GpuSurfaceLookup {
 public:
  GpuSurfaceLookup() {}

  GpuSurfaceLookup(const GpuSurfaceLookup&) = delete;
  GpuSurfaceLookup& operator=(const GpuSurfaceLookup&) = delete;

  virtual ~GpuSurfaceLookup() {}

  static GpuSurfaceLookup* GetInstance();
  static void InitInstance(GpuSurfaceLookup* lookup);

  virtual SurfaceRecord AcquireJavaSurface(int surface_id) = 0;
};

}  // namespace gpu

#endif  // GPU_IPC_COMMON_GPU_SURFACE_LOOKUP_H_
