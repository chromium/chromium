// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_CONFIG_WEBGL_RENDERER_BLOCK_POLICY_H_
#define GPU_CONFIG_WEBGL_RENDERER_BLOCK_POLICY_H_

#include "gpu/config/gpu_config_export.h"

namespace base {
struct Feature;
}

namespace gpu {

struct GPUInfo;

// Returns true if `feature` is enabled and applies to `gpu_info`.
//
// Reads the following optional Finch `base::FeatureParam`s directly from
// `feature` (so multiple WebGL hardening features can share the same matching
// logic without a separate param-holder feature):
// - `blocklist_only` (bool, default false): when false, matches all GPUs; when
//   true, matches only GPUs matching the blocklist params below.
// - `gl_vendor` (string, default ""): `|`-separated `base::MatchPattern()`
//   patterns matched against raw `GPUInfo::gl_vendor`. Note: under ANGLE this
//   is typically `"Google Inc. (<vendor>)"` or `"Google Inc."`. Because
//   `gl_renderer` defaults to `"*PowerVR*"`, a Finch config matching only by
//   `gl_vendor` must also explicitly set `gl_renderer=""`.
// - `gl_renderer` (string, default "*PowerVR*"): `|`-separated
//   `base::MatchPattern()` patterns matched against `GPUInfo::gl_renderer`.
// - `gl_backends` (string, default "*"): `|`-separated patterns matched
//   against the backend derived from `GpuControlList::ProcessANGLEGLRenderer()`
//   ("gles", "angle_gl", "angle_gles", "angle_vulkan"). Android system
//   ANGLE-on-Vulkan drivers (e.g. Pixel 11, reported as a nested
//   `"ANGLE (<vendor>, ANGLE (*Vulkan*), OpenGL ES ...)"` renderer) are also
//   classified as `"angle_vulkan"` so `gl_backends="gles|angle_gles"` exempts
//   them alongside direct Chrome ANGLE-on-Vulkan. Note: this classification is
//   Android/GLES-oriented — non-ANGLE strings map to "gles" and
//   non-Vulkan/non-GLES ANGLE strings (e.g. D3D11/Metal) map to "angle_gl".
// - `exempt_android_models` (string, default ""): `|`-separated patterns
//   matched against `GPUInfo::machine_model_name` on Android.
//
// When `blocklist_only` is true, if `gl_vendor` and `gl_renderer` are both
// empty, or if `gpu_info.gl_renderer` has not been collected yet, returns
// false so a misconfigured list cannot block every GPU.
GPU_CONFIG_EXPORT bool IsWebGLFeatureEnabledForGpu(const base::Feature& feature,
                                                   const GPUInfo& gpu_info);

// Returns true if WebGL must be blocked for `gpu_info` by
// `features::kBlockWebGL`.
//
// This is a security mitigation for GPU drivers with vulnerabilities that are
// reachable from WebGL but cannot be detected at runtime.
GPU_CONFIG_EXPORT bool IsWebGLBlocked(const GPUInfo& gpu_info);

}  // namespace gpu

#endif  // GPU_CONFIG_WEBGL_RENDERER_BLOCK_POLICY_H_
