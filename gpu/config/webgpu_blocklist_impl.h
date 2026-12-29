// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_CONFIG_WEBGPU_BLOCKLIST_IMPL_H_
#define GPU_CONFIG_WEBGPU_BLOCKLIST_IMPL_H_

#include <cstdint>
#include <string>

#include "gpu/config/gpu_config_export.h"

namespace wgpu {
class Adapter;
struct AdapterInfo;
}

// Bitmask of blocklist reasons.
// These values are persisted to logs as a bitmask. Entries should not be
// renumbered and numeric values should never be reused.
// LINT.IfChange(WebGPUBlocklistReason)
enum class WebGPUBlocklistReason : int32_t {
  None = 0,

  // Cross-platform:
  // Matched an entry in the Finch/CLI adapter blocklist string (other than
  // StringPatternQualcommWindows and StringPatternImgTec).
  StringPatternOther = 1 << 0,
  // Software/CPU adapter (e.g. SwiftShader, WARP).
  CPUAdapter = 1 << 1,

  // Windows:
  // D3D11 backend is not yet enabled for WebGPU.
  D3D11 = 1 << 2,
  // 32-bit x86 NVIDIA D3D12 indirect compute root constants bug.
  IndirectComputeRootConstants = 1 << 3,
  // 32-bit x86 D3D Shader Model 6.0+ invalid consteval 22nd-bit bug.
  Consteval22ndBit = 1 << 4,
  // Unqualified GPU vendor on Windows D3D12.
  WindowsLimitedSupport = 1 << 5,
  // Qualcomm Windows D3D12 when kWebGPUQualcommWindows is disabled.
  QualcommWindows = 1 << 6,
  // Qualcomm Windows adapter matched the Finch/CLI blocklist string.
  StringPatternQualcommWindows = 1 << 7,

  // Android:
  // Samsung Xclipse GPU (0x144D), not yet qualified on Android.
  AndroidSamsungXclipse = 1 << 8,
  // Huawei Maleoon GPU (0x19E5), not yet qualified on Android.
  AndroidHuawei = 1 << 9,
  // Imagination PowerVR (0x1010) on Android < 16 (Vulkan).
  AndroidImgTecOldOS = 1 << 10,
  // ARM Mali (0x13B5) on Android < 12 (Vulkan).
  AndroidARMOldOS = 1 << 11,
  // Qualcomm Adreno (0x5143) on Android < 12 (Vulkan).
  AndroidQualcommOldOS = 1 << 12,
  // Intel (0x8086) on Android < 12 (Vulkan).
  AndroidIntelOldOS = 1 << 13,
  // Any other unqualified GPU vendor on Android.
  AndroidOtherVendor = 1 << 14,
  // Imagination PowerVR adapter matched the Finch/CLI blocklist string.
  StringPatternImgTec = 1 << 15,
  // Imagination PowerVR (0x1010) on Android OpenGLES.
  AndroidImgTecOpenGLES = 1 << 17,

  // ChromeOS:
  // AMD device 0x98e4 lacks VK_EXT_image_drm_format_modifier support.
  AMDMissingDrmFormatModifier = 1 << 16,

  // When adding an enum, update kKnownReasons with a description.
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/gpu/enums.xml:WebGPUBlocklistReason)

inline constexpr WebGPUBlocklistReason operator|(WebGPUBlocklistReason l,
                                                 WebGPUBlocklistReason r) {
  return static_cast<WebGPUBlocklistReason>(static_cast<int32_t>(l) |
                                            static_cast<int32_t>(r));
}

inline constexpr WebGPUBlocklistReason operator&(WebGPUBlocklistReason l,
                                                 WebGPUBlocklistReason r) {
  return static_cast<WebGPUBlocklistReason>(static_cast<int32_t>(l) &
                                            static_cast<int32_t>(r));
}

inline constexpr WebGPUBlocklistReason operator~(WebGPUBlocklistReason v) {
  return static_cast<WebGPUBlocklistReason>(~static_cast<int32_t>(v));
}

inline constexpr WebGPUBlocklistReason& operator&=(WebGPUBlocklistReason& l,
                                                   WebGPUBlocklistReason r) {
  l = l & r;
  return l;
}

inline constexpr WebGPUBlocklistReason& operator|=(WebGPUBlocklistReason& l,
                                                   WebGPUBlocklistReason r) {
  l = l | r;
  return l;
}

namespace gpu {

struct WebGPUBlocklistResultImpl {
  bool blocked;
  std::string reason;
  WebGPUBlocklistReason reason_flags = WebGPUBlocklistReason::None;
};

struct WebGPUBlocklistOptions {
  std::string_view blocklist_string = "";
  WebGPUBlocklistReason ignores = WebGPUBlocklistReason::None;
};

namespace detail {
GPU_CONFIG_EXPORT WebGPUBlocklistReason
GetWebGPUAdapterBlocklistReason(const wgpu::AdapterInfo& info,
                                const WebGPUBlocklistOptions& options);
}  // namespace detail

GPU_CONFIG_EXPORT WebGPUBlocklistResultImpl
IsWebGPUAdapterBlocklisted(const wgpu::Adapter& adapter,
                           WebGPUBlocklistOptions options = {});

GPU_CONFIG_EXPORT WebGPUBlocklistResultImpl
IsWebGPUAdapterBlocklisted(const wgpu::AdapterInfo& info,
                           WebGPUBlocklistOptions options = {});
}  // namespace gpu

#endif  // GPU_CONFIG_WEBGPU_BLOCKLIST_IMPL_H_
