// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_switches.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_display_initializer.h"

namespace {

TEST(EGLInitializationDisplaysTest, DisableD3D11) {
  std::unique_ptr<base::CommandLine> command_line(
      new base::CommandLine(base::CommandLine::NO_PROGRAM));

  std::vector<gl::DisplayType> displays;

  // using disable-d3d11 workaround with the default --use-angle should never
  // return D3D11.
  gl::GlWorkarounds old_workarounds = gl::GetGlWorkarounds();
  gl::GlWorkarounds workarounds = {
      .disable_d3d11 = true,
  };
  gl::SetGlWorkarounds(workarounds);
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_D3D11));

  // Specifically requesting D3D11 should always return it if the extension is
  // available
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationD3D11Name);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_D3D11));
  EXPECT_EQ(displays.size(), 1u);

  // Specifically requesting D3D11 should not return D3D11 if the extension is
  // not available
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(false, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_D3D11));

  gl::SetGlWorkarounds(old_workarounds);
}

TEST(EGLInitializationDisplaysTest, DisableVulkan) {
  base::ScopedClosureRunner reset_angle_vulkan(base::BindOnce(
      &gl::SetANGLEVulkanDisabledForTesting, gl::IsANGLEVulkanDisabled()));
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitFromCommandLine(
      base::StrCat(
          {features::kVulkan.name, ",", features::kDefaultANGLEVulkan.name}),
      /*disable_features=*/"");

  const base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  std::vector<gl::DisplayType> displays;

  // Disabling ANGLE/Vulkan with the default --use-angle should never return
  // ANGLE_VULKAN, even when only Vulkan is supported or DefaultANGLEVulkan
  // is enabled.
  gl::SetANGLEVulkanDisabledForTesting(false);
  EXPECT_FALSE(gl::IsANGLEVulkanDisabled());
#if BUILDFLAG(ENABLE_VULKAN)
  // Baseline: with DefaultANGLEVulkan enabled and ANGLE/Vulkan not disabled,
  // ANGLE_VULKAN should be selected by default.
  gl::init::GetEGLInitDisplaysForTesting(
      /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
      /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
      /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
      /*supports_angle_metal=*/false, &command_line, &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
  displays.clear();
#endif  // BUILDFLAG(ENABLE_VULKAN)
  gl::DisableANGLEVulkan();
  EXPECT_TRUE(gl::IsANGLEVulkanDisabled());
  gl::init::GetEGLInitDisplaysForTesting(
      /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
      /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
      /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
      /*supports_angle_metal=*/false, &command_line, &displays);
  EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGLES));

  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(
      /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/false,
      /*supports_angle_null=*/false, /*supports_angle_vulkan=*/true,
      /*supports_angle_swiftshader=*/false, /*supports_angle_opengl_egl=*/false,
      /*supports_angle_metal=*/false, &command_line, &displays);
  EXPECT_TRUE(displays.empty());

  // Requesting --use-angle=vulkan or --use-angle=vulkan-null when
  // ANGLE/Vulkan is disabled should also fall back to default ANGLE OpenGL/GLES
  // displays instead of selecting ANGLE_VULKAN or ANGLE_VULKAN_NULL.
  {
    base::CommandLine vulkan_command_line(base::CommandLine::NO_PROGRAM);
    vulkan_command_line.AppendSwitchASCII(switches::kUseANGLE,
                                          gl::kANGLEImplementationVulkanName);
    displays.clear();
    gl::init::GetEGLInitDisplaysForTesting(
        /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
        /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
        /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
        /*supports_angle_metal=*/false, &vulkan_command_line, &displays);
    EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
    EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGLES));
  }

  {
    base::CommandLine vulkan_null_command_line(base::CommandLine::NO_PROGRAM);
    vulkan_null_command_line.AppendSwitchASCII(
        switches::kUseANGLE, gl::kANGLEImplementationVulkanNULLName);
    displays.clear();
    gl::init::GetEGLInitDisplaysForTesting(
        /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
        /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
        /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
        /*supports_angle_metal=*/false, &vulkan_null_command_line, &displays);
    EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
    EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_VULKAN_NULL));
    EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGLES));
  }

  // Requesting --use-angle=swiftshader should still select ANGLE_SWIFTSHADER
  // when ANGLE/Vulkan is disabled.
  {
    base::CommandLine swiftshader_command_line(base::CommandLine::NO_PROGRAM);
    swiftshader_command_line.AppendSwitchASCII(
        switches::kUseANGLE, gl::kANGLEImplementationSwiftShaderName);
    displays.clear();
    gl::init::GetEGLInitDisplaysForTesting(
        /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
        /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
        /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
        /*supports_angle_metal=*/false, &swiftshader_command_line, &displays);
    EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_SWIFTSHADER));
    EXPECT_EQ(displays.size(), 1u);
  }
}

TEST(EGLInitializationDisplaysTest,
     DefaultANGLEVulkanAllowedWithoutGaneshVulkan) {
  base::ScopedClosureRunner reset_angle_vulkan(base::BindOnce(
      &gl::SetANGLEVulkanDisabledForTesting, gl::IsANGLEVulkanDisabled()));
  // Enable DefaultANGLEVulkan from the command line while disabling Ganesh
  // Vulkan (e.g. Skia/Graphite/Vulkan without kVulkan).
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitFromCommandLine(features::kDefaultANGLEVulkan.name,
                                          features::kVulkan.name);

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  std::vector<gl::DisplayType> displays;

  gl::SetANGLEVulkanDisabledForTesting(false);
  EXPECT_EQ(static_cast<bool>(BUILDFLAG(ENABLE_VULKAN)),
            features::IsDefaultANGLEVulkan());
#if BUILDFLAG(ENABLE_VULKAN)
  gl::init::GetEGLInitDisplaysForTesting(
      /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
      /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
      /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
      /*supports_angle_metal=*/false, &command_line, &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
#endif  // BUILDFLAG(ENABLE_VULKAN)

  gl::DisableANGLEVulkan();
  EXPECT_FALSE(features::IsDefaultANGLEVulkan());
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(
      /*supports_angle_d3d=*/false, /*supports_angle_opengl=*/true,
      /*supports_angle_null=*/true, /*supports_angle_vulkan=*/true,
      /*supports_angle_swiftshader=*/true, /*supports_angle_opengl_egl=*/true,
      /*supports_angle_metal=*/false, &command_line, &displays);
  EXPECT_FALSE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGLES));
}

TEST(EGLInitializationDisplaysTest, DefaultRenderers) {
  std::unique_ptr<base::CommandLine> command_line(
      new base::CommandLine(base::CommandLine::NO_PROGRAM));

  // Default without --use-angle flag
  std::vector<gl::DisplayType> default_no_flag_displays;
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(),
                                         &default_no_flag_displays);
  EXPECT_FALSE(default_no_flag_displays.empty());

  // Default with --use-angle flag
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationDefaultName);
  std::vector<gl::DisplayType> default_with_flag_displays;
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(),
                                         &default_with_flag_displays);
  EXPECT_FALSE(default_with_flag_displays.empty());

  // Make sure the same results are returned
  EXPECT_EQ(default_no_flag_displays, default_with_flag_displays);
}

TEST(EGLInitializationDisplaysTest, NonDefaultRenderers) {
  std::unique_ptr<base::CommandLine> command_line(
      new base::CommandLine(base::CommandLine::NO_PROGRAM));

  std::vector<gl::DisplayType> displays;

  // OpenGL
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationOpenGLName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGL));
  EXPECT_EQ(displays.size(), 1u);

  // OpenGLES
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationOpenGLESName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGLES));
  EXPECT_EQ(displays.size(), 1u);

  // Null
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationNullName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_NULL));
  EXPECT_EQ(displays.size(), 1u);

  // Vulkan
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationVulkanName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_VULKAN));
  EXPECT_EQ(displays.size(), 1u);

  // Vulkan/SwiftShader
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationSwiftShaderName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_SWIFTSHADER));
  EXPECT_EQ(displays.size(), 1u);

  // OpenGL EGL
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationOpenGLEGLName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGL_EGL));
  EXPECT_EQ(displays.size(), 1u);

  // OpenGLES EGL
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationOpenGLESEGLName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_OPENGLES_EGL));
  EXPECT_EQ(displays.size(), 1u);

  // Metal
  command_line->AppendSwitchASCII(switches::kUseANGLE,
                                  gl::kANGLEImplementationMetalName);
  displays.clear();
  gl::init::GetEGLInitDisplaysForTesting(true, true, true, true, true, true,
                                         true, command_line.get(), &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::ANGLE_METAL));
  EXPECT_EQ(displays.size(), 1u);
}

TEST(EGLInitializationDisplaysTest, NoExtensions) {
  std::unique_ptr<base::CommandLine> command_line(
      new base::CommandLine(base::CommandLine::NO_PROGRAM));

  // With no angle platform extensions, only DEFAULT should be available
  std::vector<gl::DisplayType> displays;
  gl::init::GetEGLInitDisplaysForTesting(false, false, false, false, false,
                                         false, false, command_line.get(),
                                         &displays);
  EXPECT_TRUE(std::ranges::contains(displays, gl::DEFAULT));
  EXPECT_EQ(displays.size(), 1u);
}

#if BUILDFLAG(IS_APPLE)
TEST(EGLInitializationDisplaysTest, ANGLEPurgeableBufferPoolFeature) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);

  {
    // By default, the feature is disabled and should not be added to
    // enabled_features.
    std::vector<std::string> enabled_features;
    std::vector<std::string> disabled_features;
    features::GetANGLEFeaturesFromCommandLineAndFinch(
        &command_line, enabled_features, disabled_features);
    EXPECT_FALSE(
        std::ranges::contains(enabled_features, "purgeableBufferPool"));
  }

  {
    // When kANGLEPurgeableBufferPool is enabled, "purgeableBufferPool" should
    // be added to enabled_features.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kANGLEPurgeableBufferPool);

    std::vector<std::string> enabled_features;
    std::vector<std::string> disabled_features;
    features::GetANGLEFeaturesFromCommandLineAndFinch(
        &command_line, enabled_features, disabled_features);
    EXPECT_TRUE(std::ranges::contains(enabled_features, "purgeableBufferPool"));
  }
}
#endif  // BUILDFLAG(IS_APPLE)

}  // namespace
