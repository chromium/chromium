// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/config/webgl_renderer_block_policy.h"

#include <string>

#include "base/metrics/field_trial_params.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gpu {

namespace {

constexpr char kPowerVRNativeRenderer[] = "PowerVR Rogue GE8320";
constexpr char kPowerVRAngleGlesRenderer[] =
    "ANGLE (Imagination Technologies, PowerVR Rogue GE8320, OpenGL ES 3.2)";
constexpr char kPowerVRAngleVulkanRenderer[] =
    "ANGLE (Imagination Technologies, Vulkan 1.3.277 (PowerVR D-Series "
    "DXT-48-1536 MC1 (0x12345678)), PowerVR-26.1)";
constexpr char kPowerVRSystemAngleVulkanRenderer[] =
    "ANGLE (Google Inc. (Imagination Technologies), "
    "ANGLE (Imagination Technologies Vulkan 1.4.317 (PowerVR C-Series "
    "CXTP-48-1536 MC1 (0x70061042)) PowerVR C-Series Vulkan "
    "Driver-1.662.3024), OpenGL ES 3.2.0 (ANGLE 2.1.0))";
constexpr char kPowerVRUnwrappedSystemAngleVulkanRenderer[] =
    "ANGLE (Imagination Technologies Vulkan 1.4.317 (PowerVR C-Series "
    "CXTP-48-1536 MC1 (0x70061042)) PowerVR C-Series Vulkan "
    "Driver-1.662.3024)";
constexpr char kOtherRenderer[] = "Mali-G78";

GPUInfo MakeGpuInfo(const std::string& gl_vendor,
                    const std::string& gl_renderer) {
  GPUInfo gpu_info;
  gpu_info.gl_vendor = gl_vendor;
  gpu_info.gl_renderer = gl_renderer;
  return gpu_info;
}

class WebGLBlockPolicyTest : public testing::Test {
 protected:
  void EnableBlocklistOnlyWithParams(base::FieldTrialParams params) {
    params["blocklist_only"] = "true";
    feature_list_.Reset();
    feature_list_.InitAndEnableFeatureWithParameters(features::kBlockWebGL,
                                                     params);
  }

  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

TEST_F(WebGLBlockPolicyTest, NotBlockedByDefault) {
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_FALSE(IsWebGLBlocked(MakeGpuInfo("ARM", kOtherRenderer)));
}

TEST_F(WebGLBlockPolicyTest, GlobalFlagBlocksAllGpus) {
  feature_list_.InitAndEnableFeature(features::kBlockWebGL);
  EXPECT_TRUE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_TRUE(IsWebGLBlocked(MakeGpuInfo("ARM", kOtherRenderer)));
  EXPECT_TRUE(IsWebGLBlocked(MakeGpuInfo("", "")));
}

TEST_F(WebGLBlockPolicyTest, BlocklistDefaultsMatchPowerVROnAllBackends) {
  EnableBlocklistOnlyWithParams({});
  EXPECT_TRUE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_TRUE(
      IsWebGLBlocked(MakeGpuInfo("Google Inc.", kPowerVRAngleGlesRenderer)));
  EXPECT_TRUE(
      IsWebGLBlocked(MakeGpuInfo("Google Inc.", kPowerVRAngleVulkanRenderer)));
  EXPECT_FALSE(IsWebGLBlocked(MakeGpuInfo("ARM", kOtherRenderer)));
}

TEST_F(WebGLBlockPolicyTest, NoMatchBeforeGLStringsAreCollected) {
  EnableBlocklistOnlyWithParams({{"gl_renderer", "*"}});
  EXPECT_FALSE(IsWebGLBlocked(MakeGpuInfo("", "")));
}

TEST_F(WebGLBlockPolicyTest, EmptyVendorAndRendererMatchNothing) {
  EnableBlocklistOnlyWithParams({{"gl_vendor", ""}, {"gl_renderer", ""}});
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_FALSE(IsWebGLBlocked(MakeGpuInfo("ARM", kOtherRenderer)));
}

TEST_F(WebGLBlockPolicyTest, VendorAndRendererMustBothMatch) {
  EnableBlocklistOnlyWithParams(
      {{"gl_vendor", "*Imagination*"}, {"gl_renderer", "*PowerVR*"}});
  EXPECT_TRUE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_FALSE(
      IsWebGLBlocked(MakeGpuInfo("Some Other Vendor", kPowerVRNativeRenderer)));
}

TEST_F(WebGLBlockPolicyTest, MultiplePatterns) {
  EnableBlocklistOnlyWithParams({{"gl_renderer", "*Adreno*|*Mali*"}});
  EXPECT_TRUE(IsWebGLBlocked(MakeGpuInfo("ARM", kOtherRenderer)));
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
}

TEST_F(WebGLBlockPolicyTest, BackendsCanExemptAngleVulkan) {
  EnableBlocklistOnlyWithParams(
      {{"gl_renderer", "*PowerVR*"}, {"gl_backends", "gles|angle_gles"}});
  EXPECT_TRUE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_TRUE(
      IsWebGLBlocked(MakeGpuInfo("Google Inc.", kPowerVRAngleGlesRenderer)));
  EXPECT_FALSE(
      IsWebGLBlocked(MakeGpuInfo("Google Inc.", kPowerVRAngleVulkanRenderer)));
  // Android system ANGLE-on-Vulkan (e.g. Pixel 11) is also classified as
  // angle_vulkan whether wrapped by Chrome's ANGLE-on-GLES or unwrapped.
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Google Inc. (Google Inc. (Imagination Technologies))",
                  kPowerVRSystemAngleVulkanRenderer)));
  EXPECT_FALSE(
      IsWebGLBlocked(MakeGpuInfo("Google Inc. (Imagination Technologies)",
                                 kPowerVRUnwrappedSystemAngleVulkanRenderer)));
}

TEST_F(WebGLBlockPolicyTest, VendorOnlyMatchingRequiresEmptyRendererParam) {
  EnableBlocklistOnlyWithParams({{"gl_vendor", "*ARM*"}, {"gl_renderer", ""}});
  EXPECT_TRUE(IsWebGLBlocked(MakeGpuInfo("ARM", kOtherRenderer)));
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
}

TEST_F(WebGLBlockPolicyTest, EmptyBackendsParamMatchesAllBackends) {
  EnableBlocklistOnlyWithParams(
      {{"gl_renderer", "*PowerVR*"}, {"gl_backends", ""}});
  EXPECT_TRUE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EXPECT_TRUE(
      IsWebGLBlocked(MakeGpuInfo("Google Inc.", kPowerVRAngleVulkanRenderer)));
}

TEST_F(WebGLBlockPolicyTest, DelimiterAndWhitespaceOnlyPatternsMatchNothing) {
  EnableBlocklistOnlyWithParams({{"gl_renderer", "|"}});
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
  EnableBlocklistOnlyWithParams({{"gl_renderer", "   "}});
  EXPECT_FALSE(IsWebGLBlocked(
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer)));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(WebGLBlockPolicyTest, ExemptAndroidModels) {
  EnableBlocklistOnlyWithParams(
      {{"gl_renderer", "*PowerVR*"},
       {"exempt_android_models", "Pixel 10*|OtherModel"}});
  GPUInfo exempt_exact =
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer);
  exempt_exact.machine_model_name = "OtherModel";
  EXPECT_FALSE(IsWebGLBlocked(exempt_exact));

  GPUInfo exempt_wildcard =
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer);
  exempt_wildcard.machine_model_name = "Pixel 10 Pro";
  EXPECT_FALSE(IsWebGLBlocked(exempt_wildcard));

  GPUInfo non_exempt =
      MakeGpuInfo("Imagination Technologies", kPowerVRNativeRenderer);
  non_exempt.machine_model_name = "Pixel 9";
  EXPECT_TRUE(IsWebGLBlocked(non_exempt));
}
#endif

}  // namespace gpu
