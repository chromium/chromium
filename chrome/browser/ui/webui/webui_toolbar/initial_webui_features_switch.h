// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_INITIAL_WEBUI_FEATURES_SWITCH_H_
#define CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_INITIAL_WEBUI_FEATURES_SWITCH_H_

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/raw_ptr_exclusion.h"

namespace base {
class CommandLine;
}  // namespace base

namespace webui_toolbar {

struct InitialWebUIFeatureParam {
  std::string_view name;
  std::string_view value;
};

struct InitialWebUIFeature {
  std::string_view name;
  // Always points to constexpr static storage.
  RAW_PTR_EXCLUSION base::span<const InitialWebUIFeatureParam> params;
};

namespace internal {

inline constexpr auto kInitialWebUISurfaceSyncParams =
    std::to_array<InitialWebUIFeatureParam>({
        {"deadline_in_frames", "12000"},
        {"renderer_commit_delay_ms", "100000"},
    });

inline constexpr auto kOmniboxPopupDeferCreationParams =
    std::to_array<InitialWebUIFeatureParam>({
        {"defer_until_first_tab_paint", "true"},
    });

inline constexpr auto kTopChromeWebUIPrerenderingParams =
    std::to_array<InitialWebUIFeatureParam>({
        {"TopChromeWebUIPrerenderingAtStartup", "false"},
        {"TopChromeWebUIPrerenderingUnbound", "true"},
    });

inline constexpr auto kWebiumMetricsMappingParams =
    std::to_array<InitialWebUIFeatureParam>({
        {"config",
         "CjsKOUV2ZW50TGF0ZW5jeS5HZXN0dXJlU2Nyb2xsVXBkYXRlLlRv"
         "dWNoc2NyZWVuLlRvdGFsTGF0ZW5jeQooCiZQYWdlTG9hZC5JbnRl"
         "cmFjdGl2ZVRpbWluZy5JbnB1dERlbGF5Mwo4CjZHcmFwaGljcy5T"
         "bW9vdGhuZXNzLlBlcmNlbnREcm9wcGVkRnJhbWVzMy5BbGxTZXF1"
         "ZW5jZXM="},
    });

inline constexpr auto kWebUIReloadButtonParams =
    std::to_array<InitialWebUIFeatureParam>({
        {"WebUIReloadButtonBypassLoaderThrottles", "true"},
        {"WebUIReloadButtonKeepVisibleUntilPaint", "true"},
        {"WebUIReloadButtonPrewarmWebUI", "true"},
        {"WebUIReloadButtonPrewarmWebUIPreNavigate", "true"},
        {"WebUIReloadButtonProfilePrewarming", "true"},
        {"WebUIReloadButtonRestartUnresponsive", "true"},
        {"WebUIReloadButtonRestartUnresponsiveRenderersTimeout", "5s"},
    });

}  // namespace internal

// General startup-optimization subset of `WebUIReloadButtonStudy`, enabled
// standalone by `--initial-webui-features=startup-optimizations` (used by
// `browser_startup_optimization.crossbench`) and combined with
// `kInitialWebUISpecificFeatures` for
// `--initial-webui-features=enabled|disabled` and `#webui-toolbar`. Keep
// entries (and parameter keys within each entry) in case-insensitive
// alphabetical order.
// TODO(crbug.com/458578081): Merge back into a single list once these startup
// optimizations launch or fold into default browser startup.
inline constexpr auto kStartupOptimizationFeatures =
    std::to_array<InitialWebUIFeature>({
        {"ContentStartupOptimizations"},
        {"DeferBackgroundTabLoadsWhileVisiblePageLoads"},
        {"GpuPersistentCacheAsyncInitialize"},
        {"GtkCacheNavButtonIcons"},
        {"GtkPrefetchNavButtonIcons"},
        {"InitialWebUIChromeOptimizations"},
        {"InitialWebUIWithoutSpellCheckForNtp"},
        {"InitialWebUIWithoutTranslateForNtp"},
        {"LazyKeyedServiceInstantiation"},
        {"MacPumpTasksBeforeFinishLaunching"},
        {"OptimizeVariationsIpc"},
        {"PrioritizeCompositorTaskRunnerOnStartup"},
        {"PrioritizeResizeTaskRunnerOnStartup"},
        {"PrioritizeWebUINavigationURLLoader"},
        {"SkipRedundantInitialDwmFrameExtension"},
        {"TopSitesUserBlockingInit"},
        {"WebUIBundledCodeCache"},
        {"WebUIBundledCodeCacheForNewTabPage"},
        {"WebUISyncDataPipeWrite"},
    });

// Remaining `WebUIReloadButtonStudy` rollout features (outside
// `kStartupOptimizationFeatures`), disabled by
// `--initial-webui-features=startup-optimizations` and combined with
// `kStartupOptimizationFeatures` for
// `--initial-webui-features=enabled|disabled` and `#webui-toolbar` (which
// appends `WebUIToolbar` via `kWebUIToolbarEnableFeatures`). Keep entries (and
// parameter keys within each entry) in case-insensitive alphabetical order and
// disjoint from `kStartupOptimizationFeatures`.
inline constexpr auto kInitialWebUISpecificFeatures =
    std::to_array<InitialWebUIFeature>({
        {"BypassOutdatedSurfaceActivation"},
        {"DeferHistoryBackendInit"},
        {"DeferLayoutDuringBrowserStartup"},
        {"DeferSessionStorageScavengingOnStartup"},
        {"DeferSpellcheckInitialization"},
        {"InitialWebUI"},
        {"InitialWebUISurfaceSync", internal::kInitialWebUISurfaceSyncParams},
        {"InitialWebUIWithoutExtensions"},
        {"MacDeferInputContextUntilFirstPaint"},
        {"OmniboxAimPopupDeferCreation",
         internal::kOmniboxPopupDeferCreationParams},
        {"OmniboxWebUIPopupDeferCreation",
         internal::kOmniboxPopupDeferCreationParams},
        {"OnlyUseWindowResizeHelperOnResize"},
        {"PerDependencyDeadlines"},
        {"SendGPUChannelEarly"},
        {"SkipIPCChannelPausingForNonGuests"},
        {"TopChromeWebUIPrerendering",
         internal::kTopChromeWebUIPrerenderingParams},
        {"TopChromeWebUISharedRenderer"},
        {"WebiumMetricsMapping", internal::kWebiumMetricsMappingParams},
        {"WebUIBackForwardButton"},
        {"WebUIBypassMojoConnections"},
        {"WebUIHomeButton"},
        {"WebUIReloadButton", internal::kWebUIReloadButtonParams},
        {"WebUISplitTabsButton"},
        {"WebUIToolbarFrameEvictionOptOut"},
    });

namespace internal {

consteval std::string FormatFeatureList(
    std::initializer_list<base::span<const InitialWebUIFeature>> lists,
    bool include_params,
    std::string_view suffix = "") {
  std::string out;
  for (auto list : lists) {
    for (const auto& entry : list) {
      if (!out.empty()) {
        out += ',';
      }
      out += entry.name;
      if (include_params && !entry.params.empty()) {
        char sep = ':';
        for (const auto& param : entry.params) {
          out += sep;
          out += param.name;
          out += '/';
          out += param.value;
          sep = '/';
        }
      }
    }
  }
  if (!suffix.empty()) {
    if (!out.empty()) {
      out += ',';
    }
    out += suffix;
  }
  return out;
}

template <auto kFn>
consteval auto ToStaticString() {
  constexpr size_t kSize = kFn().size() + 1;  // +1 for null terminator.
  std::array<char, kSize> out{};
  std::ranges::copy(kFn(), out.begin());
  return out;
}

inline constexpr auto kWebUIToolbarEnableFeaturesStorage = ToStaticString<[] {
  return FormatFeatureList(
      {kStartupOptimizationFeatures, kInitialWebUISpecificFeatures},
      /*include_params=*/true, "WebUIToolbar");
}>();
inline constexpr auto kWebUIToolbarDisableFeaturesStorage = ToStaticString<[] {
  return FormatFeatureList(
      {kStartupOptimizationFeatures, kInitialWebUISpecificFeatures},
      /*include_params=*/false, "WebUILocationBar,WebUIToolbar");
}>();

}  // namespace internal

inline constexpr const char* kWebUIToolbarEnableFeatures =
    internal::kWebUIToolbarEnableFeaturesStorage.data();
inline constexpr std::string_view kInitialWebUIEnableFeatures =
    std::string_view(internal::kWebUIToolbarEnableFeaturesStorage.data(),
                     internal::kWebUIToolbarEnableFeaturesStorage.size() - 1)
        .substr(0,
                internal::kWebUIToolbarEnableFeaturesStorage.size() - 1 -
                    std::string_view(",WebUIToolbar").size());
inline constexpr std::string_view kStartupOptimizationEnableFeatures =
    kInitialWebUIEnableFeatures.substr(0, []() consteval {
      return internal::FormatFeatureList({kStartupOptimizationFeatures},
                                         /*include_params=*/true)
          .size();
    }());
inline constexpr const char* kWebUIToolbarDisableFeatures =
    internal::kWebUIToolbarDisableFeaturesStorage.data();
inline constexpr std::string_view kInitialWebUISpecificDisableFeatures =
    std::string_view(internal::kWebUIToolbarDisableFeaturesStorage.data(),
                     internal::kWebUIToolbarDisableFeaturesStorage.size() - 1)
        .substr([]() consteval {
          const size_t prefix_size =
              internal::FormatFeatureList({kStartupOptimizationFeatures},
                                          /*include_params=*/false)
                  .size();
          return prefix_size == 0 ? 0 : prefix_size + 1;
        }());

// Expands `--initial-webui-features=enabled|startup-optimizations|disabled` on
// `command_line` into `--enable-features` and/or `--disable-features`,
// preserving explicit caller feature overrides.
void ExpandInitialWebUIFeaturesSwitch(base::CommandLine& command_line);

}  // namespace webui_toolbar

#endif  // CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_INITIAL_WEBUI_FEATURES_SWITCH_H_
