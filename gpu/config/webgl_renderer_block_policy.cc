// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/config/webgl_renderer_block_policy.h"

#include <string>
#include <string_view>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/notreached.h"
#include "base/strings/pattern.h"
#include "base/strings/string_split.h"
#include "build/build_config.h"
#include "gpu/config/gpu_control_list.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info.h"

namespace gpu {

namespace {

constexpr char kDefaultGLRendererPattern[] = "*PowerVR*";

std::string_view GetStringParam(const base::FieldTrialParams& params,
                                const std::string& name,
                                std::string_view default_value) {
  auto it = params.find(name);
  return it != params.end() ? std::string_view(it->second) : default_value;
}

// Returns true if `value` matches any of the `|`-separated `patterns`.
bool MatchesAnyPattern(std::string_view value, std::string_view patterns) {
  for (std::string_view pattern : base::SplitStringPiece(
           patterns, "|", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (base::MatchPattern(value, pattern)) {
      return true;
    }
  }
  return false;
}

std::string_view GetGLBackendName(std::string_view gl_renderer) {
  switch (GpuControlList::ProcessANGLEGLRenderer(gl_renderer)) {
    case GpuControlList::kGLTypeGLES:
      if (base::MatchPattern(gl_renderer, "ANGLE (*Vulkan*)")) {
        return "angle_vulkan";
      }
      return "gles";
    case GpuControlList::kGLTypeANGLE_GL:
      return "angle_gl";
    case GpuControlList::kGLTypeANGLE_GLES:
      // Android devices whose system GLES driver is ANGLE's Vulkan backend
      // (e.g. Pixel 11) report a nested ANGLE Vulkan renderer inside Chrome's
      // ANGLE-on-GLES wrapper:
      // "ANGLE (<vendor>, ANGLE (*Vulkan*), OpenGL ES ...)".
      if (base::MatchPattern(gl_renderer, "ANGLE (*, ANGLE (*Vulkan*), *)")) {
        return "angle_vulkan";
      }
      return "angle_gles";
    case GpuControlList::kGLTypeANGLE_VULKAN:
      return "angle_vulkan";
    case GpuControlList::kGLTypeNone:
      return "";
  }
  NOTREACHED();
}

}  // namespace

bool IsWebGLFeatureEnabledForGpu(const base::Feature& feature,
                                 const GPUInfo& gpu_info) {
  if (!base::FeatureList::IsEnabled(feature)) {
    return false;
  }

  base::FieldTrialParams params;
  base::GetFieldTrialParamsByFeature(feature, &params);
  if (GetStringParam(params, "blocklist_only", "false") != "true") {
    return true;
  }

  // The GL strings are collected after GL initialization. Until then nothing
  // can be matched.
  if (gpu_info.gl_renderer.empty()) {
    return false;
  }

  const std::string_view vendor_patterns =
      GetStringParam(params, "gl_vendor", "");
  const std::string_view renderer_patterns =
      GetStringParam(params, "gl_renderer", kDefaultGLRendererPattern);
  // A misconfigured list must never match every GPU.
  if (vendor_patterns.empty() && renderer_patterns.empty()) {
    return false;
  }
  if (!vendor_patterns.empty() &&
      !MatchesAnyPattern(gpu_info.gl_vendor, vendor_patterns)) {
    return false;
  }
  if (!renderer_patterns.empty() &&
      !MatchesAnyPattern(gpu_info.gl_renderer, renderer_patterns)) {
    return false;
  }

  const std::string_view backend_patterns =
      GetStringParam(params, "gl_backends", "*");
  if (!backend_patterns.empty() &&
      !MatchesAnyPattern(GetGLBackendName(gpu_info.gl_renderer),
                         backend_patterns)) {
    return false;
  }

#if BUILDFLAG(IS_ANDROID)
  const std::string_view exempt_models =
      GetStringParam(params, "exempt_android_models", "");
  if (!exempt_models.empty() && !gpu_info.machine_model_name.empty() &&
      MatchesAnyPattern(gpu_info.machine_model_name, exempt_models)) {
    return false;
  }
#endif

  return true;
}

bool IsWebGLBlocked(const GPUInfo& gpu_info) {
  return IsWebGLFeatureEnabledForGpu(features::kBlockWebGL, gpu_info);
}

}  // namespace gpu
