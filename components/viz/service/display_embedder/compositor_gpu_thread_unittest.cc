// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display_embedder/compositor_gpu_thread.h"

#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "components/viz/common/features.h"
#include "gpu/config/gpu_preferences.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/angle_implementation.h"
#include "ui/gl/gl_implementation.h"

namespace viz {
namespace {

class ScopedANGLEImplementation {
 public:
  explicit ScopedANGLEImplementation(gl::ANGLEImplementation angle_impl)
      : previous_impl_(gl::GetGLImplementationParts()) {
    gl::SetGLImplementationParts(gl::GLImplementationParts(angle_impl));
  }

  ScopedANGLEImplementation(const ScopedANGLEImplementation&) = delete;
  ScopedANGLEImplementation& operator=(const ScopedANGLEImplementation&) =
      delete;

  ~ScopedANGLEImplementation() { gl::SetGLImplementationParts(previous_impl_); }

 private:
  const gl::GLImplementationParts previous_impl_;
};

TEST(CompositorGpuThreadTest, SkipsUnusedGLContextWithANGLEVulkan) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kSkipDisabledGLContextForANGLEVulkan},
      /*disabled_features=*/{features::kSkipDisabledGLContextOnDrDC});
  ScopedANGLEImplementation angle_vulkan(gl::ANGLEImplementation::kVulkan);
  EXPECT_FALSE(
      CompositorGpuThread::ShouldInitializeGL(gpu::GrContextType::kVulkan));
}

TEST(CompositorGpuThreadTest, CreatesUnusedGLContextWithoutANGLEVulkan) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kSkipDisabledGLContextForANGLEVulkan},
      /*disabled_features=*/{features::kSkipDisabledGLContextOnDrDC});
  ScopedANGLEImplementation angle_gles(gl::ANGLEImplementation::kOpenGLES);
  EXPECT_TRUE(
      CompositorGpuThread::ShouldInitializeGL(gpu::GrContextType::kVulkan));
}

TEST(CompositorGpuThreadTest,
     SkipsUnusedGLContextWhenSkipDisabledGLContextOnDrDCEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kSkipDisabledGLContextOnDrDC);
  ScopedANGLEImplementation angle_gles(gl::ANGLEImplementation::kOpenGLES);
  EXPECT_FALSE(
      CompositorGpuThread::ShouldInitializeGL(gpu::GrContextType::kVulkan));
}

TEST(CompositorGpuThreadTest, CreatesUnusedGLContextWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kSkipDisabledGLContextOnDrDC,
                             features::kSkipDisabledGLContextForANGLEVulkan});
  ScopedANGLEImplementation angle_vulkan(gl::ANGLEImplementation::kVulkan);
  EXPECT_TRUE(
      CompositorGpuThread::ShouldInitializeGL(gpu::GrContextType::kVulkan));
}

TEST(CompositorGpuThreadTest, CheckFailsWithGLBackendAndANGLEVulkan) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kSkipDisabledGLContextForANGLEVulkan},
      /*disabled_features=*/{features::kSkipDisabledGLContextOnDrDC});
  ScopedANGLEImplementation angle_vulkan(gl::ANGLEImplementation::kVulkan);
  EXPECT_CHECK_DEATH_WITH(
      CompositorGpuThread::ShouldInitializeGL(gpu::GrContextType::kGL),
      "GetANGLEImplementation");
}

TEST(CompositorGpuThreadTest,
     CheckFailsWithGLBackendAndANGLEVulkanWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kSkipDisabledGLContextOnDrDC,
                             features::kSkipDisabledGLContextForANGLEVulkan});
  ScopedANGLEImplementation angle_vulkan(gl::ANGLEImplementation::kVulkan);
  EXPECT_CHECK_DEATH_WITH(
      CompositorGpuThread::ShouldInitializeGL(gpu::GrContextType::kGL),
      "GetANGLEImplementation");
}

}  // namespace
}  // namespace viz
