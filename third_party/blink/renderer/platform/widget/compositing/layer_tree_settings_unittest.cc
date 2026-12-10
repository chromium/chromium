// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/widget/compositing/layer_tree_settings.h"

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/byte_size.h"
#include "base/test/scoped_amount_of_physical_memory_override.h"
#include "cc/base/features.h"
#include "cc/tiles/image_decode_cache_utils.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#elif BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#include "base/time/time.h"
#include "ui/native_theme/features/native_theme_features.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/overlay_scrollbar_constants.h"
#endif

namespace blink {

// Verify desktop memory limit calculations.
#if !BUILDFLAG(IS_ANDROID)
TEST(LayerTreeSettings, IgnoreGivenMemoryPolicy) {
  auto policy =
      GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256), gfx::Size(), 1.f);
  EXPECT_EQ(512u * 1024u * 1024u, policy.bytes_limit_when_visible);
  EXPECT_EQ(gpu::MemoryAllocation::CUTOFF_ALLOW_NICE_TO_HAVE,
            policy.priority_cutoff_when_visible);
}

TEST(LayerTreeSettings, LargeScreensUseMoreMemory) {
  auto policy = GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256),
                                   gfx::Size(4096, 2160), 1.f);
  EXPECT_EQ(977272832u, policy.bytes_limit_when_visible);
  EXPECT_EQ(gpu::MemoryAllocation::CUTOFF_ALLOW_NICE_TO_HAVE,
            policy.priority_cutoff_when_visible);

  policy = GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256),
                              gfx::Size(2056, 1329), 2.f);
  EXPECT_EQ(1152u * 1024u * 1024u, policy.bytes_limit_when_visible);
  EXPECT_EQ(gpu::MemoryAllocation::CUTOFF_ALLOW_NICE_TO_HAVE,
            policy.priority_cutoff_when_visible);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
TEST(LayerTreeSettings, FluentOverlayScrollbarSettings) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kOverlayScrollbar);

  ui::NativeTheme* native_theme = ui::NativeTheme::GetInstanceForWeb();
  const bool original_use_overlay = native_theme->use_overlay_scrollbar();
  base::ScopedClosureRunner restore_overlay(
      base::BindOnce(&ui::NativeTheme::set_use_overlay_scrollbar,
                     base::Unretained(native_theme), original_use_overlay));

  for (bool use_overlay : {false, true}) {
    SCOPED_TRACE(use_overlay);
    native_theme->set_use_overlay_scrollbar(use_overlay);

    const cc::LayerTreeSettings settings = GenerateLayerTreeSettings(
        /*is_threaded=*/true, /*is_for_embedded_frame=*/false,
        /*is_for_scalable_page=*/true, gfx::Size(800, 600), 1.f);

    EXPECT_TRUE(settings.enable_fluent_overlay_scrollbar);
    EXPECT_EQ(cc::LayerTreeSettings::ANDROID_OVERLAY,
              settings.scrollbar_animator);
    EXPECT_EQ(ui::GetOverlayScrollbarFadeDelay(),
              settings.scrollbar_fade_delay);
    EXPECT_EQ(ui::GetOverlayScrollbarFadeDuration(),
              settings.scrollbar_fade_duration);
    EXPECT_EQ(base::Milliseconds(100), settings.scrollbar_thinning_duration);
    EXPECT_FALSE(settings.scrollbar_flash_once_after_scroll_update);
    EXPECT_FALSE(settings.scrollbar_flash_once_visible_on_viewport);
    EXPECT_FALSE(settings.scrollbar_flash_when_mouse_enter);
  }
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#else
namespace {

[[nodiscard]] base::ScopedClosureRunner SetIsDesktopForTesting(
    bool is_desktop = true) {
  base::android::device_info::set_is_desktop_for_testing(is_desktop);
  return base::ScopedClosureRunner(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
}

class WebViewPlatformSupport : public TestingPlatformSupport {
 public:
  bool IsSynchronousCompositingEnabledForAndroidWebView() override {
    return true;
  }
};

}  // namespace

TEST(LayerTreeSettings, DesktopAndroidMemoryPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ::features::kDesktopAndroidUnifiedCompositorLimits);
  auto reset_desktop = SetIsDesktopForTesting(true);
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override(
      base::GiB(8));

  auto policy =
      GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256), gfx::Size(), 1.f);
  EXPECT_EQ(512u * 1024u * 1024u, policy.bytes_limit_when_visible);
  EXPECT_EQ(gpu::MemoryAllocation::CUTOFF_ALLOW_NICE_TO_HAVE,
            policy.priority_cutoff_when_visible);

  policy = GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256),
                              gfx::Size(2056, 1329), 2.f);
  EXPECT_EQ(1152u * 1024u * 1024u, policy.bytes_limit_when_visible);
  EXPECT_EQ(gpu::MemoryAllocation::CUTOFF_ALLOW_NICE_TO_HAVE,
            policy.priority_cutoff_when_visible);
}

TEST(LayerTreeSettings, DesktopAndroidFeatureDisabledMemoryPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ::features::kDesktopAndroidUnifiedCompositorLimits);
  auto reset_desktop = SetIsDesktopForTesting(true);
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override(
      base::GiB(8));

  auto policy = GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256),
                                   gfx::Size(2056, 1329), 2.f);
  EXPECT_EQ(256u * 1024u * 1024u, policy.bytes_limit_when_visible);
}

TEST(LayerTreeSettings, NonDesktopAndroidMemoryPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ::features::kDesktopAndroidUnifiedCompositorLimits);
  auto reset_desktop = SetIsDesktopForTesting(false);
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override(
      base::GiB(8));

  auto policy = GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256),
                                   gfx::Size(2056, 1329), 2.f);
  EXPECT_EQ(256u * 1024u * 1024u, policy.bytes_limit_when_visible);
}

TEST(LayerTreeSettings, DesktopAndroidImageDecodeWorkingSet) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ::features::kDesktopAndroidUnifiedCompositorLimits);
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override(
      base::GiB(8));

  {
    auto reset_desktop = SetIsDesktopForTesting(true);
    size_t desktop_working_set =
        cc::ImageDecodeCacheUtils::GetWorkingSetBytesForImageDecode(
            /*for_renderer=*/true);
    EXPECT_EQ(256u * 1024u * 1024u, desktop_working_set);
  }

  {
    auto reset_desktop = SetIsDesktopForTesting(false);
    size_t non_desktop_working_set =
        cc::ImageDecodeCacheUtils::GetWorkingSetBytesForImageDecode(
            /*for_renderer=*/true);
    EXPECT_EQ(128u * 1024u * 1024u, non_desktop_working_set);
  }
}

TEST(LayerTreeSettings, DesktopAndroidWebViewMemoryPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ::features::kDesktopAndroidUnifiedCompositorLimits);
  auto reset_desktop = SetIsDesktopForTesting(true);
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override(
      base::GiB(8));

  ScopedTestingPlatformSupport<WebViewPlatformSupport> platform;

  auto policy = GetGpuMemoryPolicy(cc::ManagedMemoryPolicy(256),
                                   gfx::Size(2056, 1329), 2.f);
  EXPECT_EQ(256u * 1024u * 1024u, policy.bytes_limit_when_visible);
}
#endif

}  // namespace blink
