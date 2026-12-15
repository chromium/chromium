// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GL_GL_SWITCHES_H_
#define UI_GL_GL_SWITCHES_H_

// Defines all the command-line switches used by ui/gl.

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/gl_export.h"

namespace gl {

// The GL implementation names that can be passed to --use-gl.
GL_EXPORT extern const char kGLImplementationEGLName[];
GL_EXPORT extern const char kGLImplementationANGLEName[];
GL_EXPORT extern const char kGLImplementationMockName[];
GL_EXPORT extern const char kGLImplementationStubName[];
GL_EXPORT extern const char kGLImplementationDisabledName[];

GL_EXPORT extern const char kANGLEImplementationDefaultName[];
GL_EXPORT extern const char kANGLEImplementationD3D11Name[];
GL_EXPORT extern const char kANGLEImplementationD3D11on12Name[];
GL_EXPORT extern const char kANGLEImplementationD3D11WarpName[];
GL_EXPORT extern const char kANGLEImplementationD3D11WarpForWebGLName[];
GL_EXPORT extern const char kANGLEImplementationOpenGLName[];
GL_EXPORT extern const char kANGLEImplementationOpenGLEGLName[];
GL_EXPORT extern const char kANGLEImplementationOpenGLESName[];
GL_EXPORT extern const char kANGLEImplementationOpenGLESEGLName[];
GL_EXPORT extern const char kANGLEImplementationNullName[];
GL_EXPORT extern const char kANGLEImplementationVulkanName[];
GL_EXPORT extern const char kANGLEImplementationSwiftShaderName[];
GL_EXPORT extern const char kANGLEImplementationSwiftShaderForWebGLName[];
GL_EXPORT extern const char kANGLEImplementationMetalName[];
GL_EXPORT extern const char kANGLEImplementationNoneName[];

GL_EXPORT extern const char kANGLEImplementationD3D11NULLName[];
GL_EXPORT extern const char kANGLEImplementationOpenGLNULLName[];
GL_EXPORT extern const char kANGLEImplementationOpenGLESNULLName[];
GL_EXPORT extern const char kANGLEImplementationVulkanNULLName[];
GL_EXPORT extern const char kANGLEImplementationMetalNULLName[];

GL_EXPORT extern const char kCmdDecoderValidatingName[];
GL_EXPORT extern const char kCmdDecoderPassthroughName[];

GL_EXPORT extern const char kSwapChainFormatNV12[];
GL_EXPORT extern const char kSwapChainFormatYUY2[];
GL_EXPORT extern const char kSwapChainFormatBGRA[];
GL_EXPORT extern const char kSwapChainFormatP010[];

}  // namespace gl

namespace switches {

GL_EXPORT extern const char kDisableGpuDriverBugWorkarounds[];
GL_EXPORT extern const char kDisableGpuVsync[];
GL_EXPORT extern const char kEnableGPUServiceLogging[];
GL_EXPORT extern const char kEnableGPUServiceTracing[];
GL_EXPORT extern const char kGpuNoContextLost[];

GL_EXPORT extern const char kUseANGLE[];
#if BUILDFLAG(USE_STATIC_ANGLE)
GL_EXPORT extern const char kUseDynamicAngle[];
#endif
GL_EXPORT extern const char kUseCmdDecoder[];
GL_EXPORT extern const char kEnableANGLEFeatures[];
GL_EXPORT extern const char kDisableANGLEFeatures[];
GL_EXPORT extern const char kUseGL[];
GL_EXPORT extern const char kTestGLLib[];
GL_EXPORT extern const char kUseGpuInTests[];
GL_EXPORT extern const char kEnableSgiVideoSync[];
GL_EXPORT extern const char kDisableGLExtensions[];
GL_EXPORT extern const char kDisableDirectComposition[];
GL_EXPORT extern const char kEnableDirectCompositionVideoOverlays[];
GL_EXPORT extern const char kUseAdapterLuid[];
GL_EXPORT extern const char kEnableUnsafeSwiftShader[];
GL_EXPORT extern const char kDisableD3D11Warp[];

GL_EXPORT extern const char kDirectCompositionVideoSwapChainFormat[];
GL_EXPORT extern const char kTintDcLayer[];

GL_EXPORT extern const char kWebViewDrawFunctorUsesVulkan[];

// These flags are used by the test harness code, not passed in by users.
GL_EXPORT extern const char kDisableGLDrawingForTests[];
GL_EXPORT extern const char kOverrideUseSoftwareGLForTests[];

GL_EXPORT extern const base::span<const char* const>
    kGLSwitchesCopiedFromGpuProcessHost;

#if BUILDFLAG(IS_ANDROID)
GL_EXPORT extern const char kDisableAndroidNativeFenceSyncForTesting[];
#endif

#if BUILDFLAG(IS_WIN)
// Report a fake vsync rate (in Hz) instead of the real display refresh rate,
// skipping the wait on the real hardware vsync signal. E.g.
// --fake-vsync-rate=240 paces BeginFrames as if the display were 240Hz,
// regardless of what it actually supports, while still feeding the same
// BeginFrame path a real vsync signal would. Implemented for Windows only;
// other platforms will get equivalent support in the future.
GL_EXPORT extern const char kFakeVsyncRate[];

// Returns the fake vsync interval requested via kFakeVsyncRate on the
// command line, or nullopt if the switch isn't present or isn't a valid
// positive rate.
GL_EXPORT std::optional<base::TimeDelta> GetFakeVsyncIntervalFromCommandLine();
#endif

}  // namespace switches

namespace features {

// Mirrors a subset of information from VkPhysicalDeviceProperties.
struct GL_EXPORT VulkanPhysicalDeviceProperties {
  VulkanPhysicalDeviceProperties();
  ~VulkanPhysicalDeviceProperties();

  uint32_t driver_version = 0;
  uint32_t vendor_id = 0;
  uint32_t device_id = 0;
  std::string device_name;
};

GL_EXPORT BASE_DECLARE_FEATURE(kDCompDebugVisualization);
GL_EXPORT BASE_DECLARE_FEATURE(kDCompTripleBufferVideoSwapChain);
GL_EXPORT BASE_DECLARE_FEATURE(kDirectCompositionSoftwareOverlays);
GL_EXPORT BASE_DECLARE_FEATURE(kDirectCompositionUnlimitedOverlays);
GL_EXPORT BASE_DECLARE_FEATURE(kDesktopPlaneRemovalForMFFullScreenLetterbox);
#if BUILDFLAG(IS_WIN)
GL_EXPORT BASE_DECLARE_FEATURE(kDCLayerTree2);
enum class DCLayerTree2Mode {
  // Enable the `DCLayerTree2` to update incrementally.
  kIncremental,
  // Force the `DCLayerTree2` to not update incrementally and instead build each
  // frame from scratch. This can help diagnose issues in the incremental update
  // algorithm.
  kFromScratch,
};
extern const GL_EXPORT base::FeatureParam<DCLayerTree2Mode>
    kDCLayerTree2ModeParam;
#endif
GL_EXPORT BASE_DECLARE_FEATURE(kEGLDualGPURendering);
GL_EXPORT BASE_DECLARE_FEATURE(kDefaultANGLEVulkan);
GL_EXPORT BASE_DECLARE_FEATURE(kVulkanFromANGLE);
GL_EXPORT BASE_DECLARE_FEATURE(kDXGIWaitableSwapChain);
GL_EXPORT BASE_DECLARE_FEATURE(kGpuVsync);
GL_EXPORT BASE_DECLARE_FEATURE(kSkipVulkanBlocklist);
GL_EXPORT BASE_DECLARE_FEATURE(kVulkan);
GL_EXPORT extern const base::FeatureParam<int>
    kDXGIWaitableSwapChainMaxQueuedFrames;
GL_EXPORT BASE_DECLARE_FEATURE(kDXGISwapChainPresentInterval0);

GL_EXPORT bool IsDefaultANGLEVulkan();
GL_EXPORT bool IsUsingVulkan();
GL_EXPORT bool CheckVulkanCompatibilities(
    const VulkanPhysicalDeviceProperties& device_properties);

#if BUILDFLAG(ENABLE_VULKAN)
// Reconstructs raw VkPhysicalDeviceProperties::driverVersion from ANGLE's
// vendor-parsed VersionInfo fields. Exposed for unit testing.
GL_EXPORT uint32_t ReconstructVulkanDriverVersionForTesting(uint32_t vendor_id,
                                                            uint32_t major,
                                                            uint32_t minor,
                                                            uint32_t sub_minor,
                                                            uint32_t patch);
#endif  // BUILDFLAG(ENABLE_VULKAN)

GL_EXPORT bool SupportsEGLDualGPURendering();

}  // namespace features

#endif  // UI_GL_GL_SWITCHES_H_
