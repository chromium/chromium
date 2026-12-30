// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GL_GL_FEATURES_H_
#define UI_GL_GL_FEATURES_H_

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/gl_export.h"

namespace features {

// Controls if GPU should synchronize presentation with vsync.
GL_EXPORT bool UseGpuVsync();

// Controls if vsync interval should be based on compositor clock.
GL_EXPORT bool UseCompositorClockVSyncInterval();

#if BUILDFLAG(ENABLE_VALIDATING_COMMAND_DECODER)
// All features in alphabetical order. The features should be documented
// alongside the definition of their values in the .cc file.
GL_EXPORT BASE_DECLARE_FEATURE(kDefaultPassthroughCommandDecoder);
#endif

#if BUILDFLAG(IS_WIN)
GL_EXPORT BASE_DECLARE_FEATURE(kUseCompositorClockVSyncInterval);
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_ANDROID)
// Controls whether 2-pixel even boundary alignment is enforced for YUV 4:2:0
// and 4:2:2 SurfaceControl overlays to prevent odd-coordinate hardware scaler
// rejections.
GL_EXPORT BASE_DECLARE_FEATURE(kAndroidYuvOverlayEvenAlignment);

// Skips EGL sync waits for already-signaled sync FDs and avoids calling
// glFlush() when importing external native fences in InsertEglFenceAndWait().
GL_EXPORT BASE_DECLARE_FEATURE(kOptimizeInsertEglFenceAndWait);
#endif  // BUILDFLAG(IS_ANDROID)

GL_EXPORT bool IsAndroidFrameDeadlineEnabled();

GL_EXPORT bool UsePassthroughCommandDecoder();
GL_EXPORT bool IsANGLEValidationEnabled();
GL_EXPORT bool IsANGLEPassthroughShadersAllowed();

GL_EXPORT void GetANGLEFeaturesFromCommandLineAndFinch(
    const base::CommandLine* command_line,
    std::vector<std::string>& enabled_angle_features,
    std::vector<std::string>& disabled_angle_features);

#if BUILDFLAG(IS_APPLE)
GL_EXPORT BASE_DECLARE_FEATURE(kANGLEPurgeableBufferPool);
#endif  // BUILDFLAG(IS_APPLE)

// If SwiftShader should be allowed as a GL implementation or WebGL fallback via
// command line flags. Disallowed by default unless explicitly requested with
// --use-angle=swiftshader[-for-webgl], --enable-unsafe-swiftshader
GL_EXPORT bool IsSwiftShaderAllowed(const base::CommandLine* command_line);

// If SwiftShader is explicitly requested for WebGL via
// --use-angle=swiftshader-webgl.
GL_EXPORT bool IsSwiftShaderUsedForWebGLByCommandLine(
    const base::CommandLine* command_line);

#if BUILDFLAG(IS_WIN)
GL_EXPORT BASE_DECLARE_FEATURE(kAllowD3D11WarpFallback);

GL_EXPORT BASE_DECLARE_FEATURE(kDCompBrushes);

GL_EXPORT BASE_DECLARE_FEATURE(kDCompOnD3D12);
#endif

GL_EXPORT bool IsWARPAllowed(const base::CommandLine* command_line);

// Check if any form of software WebGL fallback is available
GL_EXPORT bool IsAnySoftwareGLAllowed(const base::CommandLine* command_line);

// Check if falling back to software GL due to crashes on hardware GL is
// allowed.
GL_EXPORT bool IsSoftwareGLFallbackDueToCrashesAllowed(
    const base::CommandLine* command_line);

#if BUILDFLAG(IS_ANDROID)
GL_EXPORT BASE_DECLARE_FEATURE(kAndroidLimitRgb565DisplayToApi32);
GL_EXPORT BASE_DECLARE_FEATURE(kAndroidSurfaceControlPartialDamage);
GL_EXPORT BASE_DECLARE_FEATURE(kAndroidSurfaceControlSetSecure);

GL_EXPORT bool PreferRGB565ResourcesForDisplay();
#endif

#if BUILDFLAG(IS_LINUX)
// Hardens in-process Linux GPU driver shader compiler heap allocations via
// allocator_shim across compile/link/pipeline scopes and dedicated driver
// shader threads (draw-time variant recompilations on the GL main thread are
// not covered). Uses a 3-tier guard-page pool with allocations right-aligned
// against trailing PROT_NONE guard pages to trap heap overflow reads and writes
// immediately, leading canaries for underflows, zero-initialization, and
// quarantine. Transitions to adaptive sampling once >50% of a tier is pinned by
// live driver state, routing non-sampled/overflow allocations to a zero-filled
// BackupRefPtr + quarantined PartitionAlloc pool. Disabled by default
// initially.
GL_EXPORT BASE_DECLARE_FEATURE(kLinuxShaderCompilerHardening);
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace features

#endif  // UI_GL_GL_FEATURES_H_
