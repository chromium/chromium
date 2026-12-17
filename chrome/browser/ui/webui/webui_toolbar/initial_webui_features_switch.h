// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_INITIAL_WEBUI_FEATURES_SWITCH_H_
#define CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_INITIAL_WEBUI_FEATURES_SWITCH_H_

#include <algorithm>
#include <array>
#include <cstddef>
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

// Single source of truth for the InitialWebUI feature list expanded by
// `--initial-webui-features=enabled|disabled` and shared with the
// `#webui-toolbar` chrome://flags entry (which appends `WebUIToolbar` via
// `kWebUIToolbarEnableFeatures`). Keep entries (and parameter keys within each
// entry) in case-insensitive alphabetical order.
inline constexpr auto kInitialWebUIFeatures =
    std::to_array<InitialWebUIFeature>({
        {"BypassOutdatedSurfaceActivation"},
        {"ContentStartupOptimizations"},
        {"DeferBackgroundTabLoadsWhileVisiblePageLoads"},
        {"DeferHistoryBackendInit"},
        {"DeferLayoutDuringBrowserStartup"},
        {"DeferSessionStorageScavengingOnStartup"},
        {"DeferSpellcheckInitialization"},
        {"GpuPersistentCacheAsyncInitialize"},
        {"GtkCacheNavButtonIcons"},
        {"GtkPrefetchNavButtonIcons"},
        {"InitialWebUI"},
        {"InitialWebUIChromeOptimizations"},
        {"InitialWebUISurfaceSync", internal::kInitialWebUISurfaceSyncParams},
        {"InitialWebUIWithoutExtensions"},
        {"InitialWebUIWithoutSpellCheckForNtp"},
        {"InitialWebUIWithoutTranslateForNtp"},
        {"LazyKeyedServiceInstantiation"},
        {"MacDeferInputContextUntilFirstPaint"},
        {"MacPumpTasksBeforeFinishLaunching"},
        {"OmniboxAimPopupDeferCreation",
         internal::kOmniboxPopupDeferCreationParams},
        {"OmniboxWebUIPopupDeferCreation",
         internal::kOmniboxPopupDeferCreationParams},
        {"OnlyUseWindowResizeHelperOnResize"},
        {"OptimizeVariationsIpc"},
        {"PerDependencyDeadlines"},
        {"PrioritizeCompositorTaskRunnerOnStartup"},
        {"PrioritizeResizeTaskRunnerOnStartup"},
        {"PrioritizeWebUINavigationURLLoader"},
        {"SendGPUChannelEarly"},
        {"SkipIPCChannelPausingForNonGuests"},
        {"SkipRedundantInitialDwmFrameExtension"},
        {"TopChromeWebUIPrerendering",
         internal::kTopChromeWebUIPrerenderingParams},
        {"TopChromeWebUISharedRenderer"},
        {"TopSitesUserBlockingInit"},
        {"WebiumMetricsMapping", internal::kWebiumMetricsMappingParams},
        {"WebUIBackForwardButton"},
        {"WebUIBundledCodeCache"},
        {"WebUIBundledCodeCacheForNewTabPage"},
        {"WebUIBypassMojoConnections"},
        {"WebUIHomeButton"},
        {"WebUIReloadButton", internal::kWebUIReloadButtonParams},
        {"WebUISplitTabsButton"},
        {"WebUISyncDataPipeWrite"},
        {"WebUIToolbarFrameEvictionOptOut"},
    });

namespace internal {

consteval std::string FormatFeatureList(bool include_params,
                                        std::string_view suffix) {
  std::string out;
  for (const auto& entry : kInitialWebUIFeatures) {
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
    out += ',';
  }
  out += suffix;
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
  return FormatFeatureList(/*include_params=*/true, "WebUIToolbar");
}>();
inline constexpr auto kWebUIToolbarDisableFeaturesStorage = ToStaticString<[] {
  return FormatFeatureList(/*include_params=*/false,
                           "WebUILocationBar,WebUIToolbar");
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
inline constexpr const char* kWebUIToolbarDisableFeatures =
    internal::kWebUIToolbarDisableFeaturesStorage.data();

// Expands `--initial-webui-features=enabled|disabled` on `command_line` into
// `--enable-features` or `--disable-features`, preserving explicit caller
// feature overrides.
void ExpandInitialWebUIFeaturesSwitch(base::CommandLine& command_line);

}  // namespace webui_toolbar

#endif  // CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_INITIAL_WEBUI_FEATURES_SWITCH_H_
