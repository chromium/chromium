// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/ui_base_features.h"

#include <stdlib.h>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ui/base/shortcut_mapping_pref_delegate.h"
#endif

namespace features {

// If enabled, generates an empty GestureScrollUpdate if the preceding TouchMove
// event had no gestures and sends both events together.
BASE_FEATURE(kSendEmptyGestureScrollUpdate, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool,
                   kSendEmptyGestureScrollUpdateFilterOutEmptyUpdates,
                   &kSendEmptyGestureScrollUpdate,
                   "filter_out_empty_updates",
                   false);

#if BUILDFLAG(IS_WIN)
// If enabled, calculate native window occlusion - Windows-only.
BASE_FEATURE(kCalculateNativeWinOcclusion, base::FEATURE_ENABLED_BY_DEFAULT);

// Once enabled, the exact behavior is dictated by the field trial param
// name `kApplyNativeOcclusionToCompositorType`.
BASE_FEATURE(kApplyNativeOcclusionToCompositor,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, native window occlusion tracking will always be used, even if
// CHROME_HEADLESS is set.
BASE_FEATURE(kAlwaysTrackNativeWindowOcclusionForTest,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, native window occlusion tracking listens for
// EVENT_OBJECT_DESTROY on top-level windows that previously occluded a tracked
// window, and recalculates occlusion when one of them is destroyed. This
// covers the case where the owning process is forcibly terminated (e.g., via
// TerminateProcess), which doesn't reliably fire EVENT_OBJECT_HIDE or
// EVENT_SYSTEM_FOREGROUND. Enabled by default; behind a feature flag so it
// can be disabled remotely via Finch if a regression is observed. See
// https://crbug.com/510416850 for context.
BASE_FEATURE(kRecalculateNativeWinOcclusionOnWindowDestroy,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, native window occlusion tracking ignores
// EVENT_OBJECT_LOCATIONCHANGE events that can't change the occlusion state of
// tracked windows: events for child windows, and events for top-level windows
// whose ability to occlude other windows and bounds haven't changed since the
// last occlusion calculation. Layered windows, for example, raise this event
// every time their contents are updated, even if they don't move. Enabled by
// default; behind a feature flag so it can be disabled remotely via Finch if a
// regression is observed.
BASE_FEATURE(kFilterNativeWinOcclusionLocationChanges,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Field trial param name for `kApplyNativeOcclusionToCompositor`.
const base::FeatureParam<std::string> kApplyNativeOcclusionToCompositorType{
    &kApplyNativeOcclusionToCompositor, "type", /*default=*/""};

// When the WindowTreeHost is occluded or hidden, resources are released and
// the compositor is hidden. See WindowTreeHost for specifics on what this
// does.
const char kApplyNativeOcclusionToCompositorTypeRelease[] = "release";
// When the WindowTreeHost is occluded the frame rate is throttled.
const char kApplyNativeOcclusionToCompositorTypeThrottle[] = "throttle";
// Release when hidden, throttle when occluded.
const char kApplyNativeOcclusionToCompositorTypeThrottleAndRelease[] =
    "throttle_and_release";

BASE_FEATURE(kHideCursorWhileTyping, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kOnlyUseWindowResizeHelperOnResize,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Re-create the CAContext on window resize to try to better synchronize the
// resize.
BASE_FEATURE(kCAContextFenceOnResize, base::FEATURE_ENABLED_BY_DEFAULT);

// Make live-resize of an NSWindow be asynchronous (so it doesn't block the
// UI thread).
BASE_FEATURE(kAsyncLiveResize, base::FEATURE_ENABLED_BY_DEFAULT);

// Keeps the NSWindow invisible (via its `alphaValue`) until the first
// compositor frame has been received.
BASE_FEATURE(kAlphaInsteadOfCATransaction, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, uses the window's occlusion state
// (NSWindowOcclusionStateVisible) in addition to -[NSWindow isOnActiveSpace] to
// detect when a window becomes visible during space transition gestures before
// the active space changes.
BASE_FEATURE(kDetectSpaceChangeViaOcclusion, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kDeprecateAltClick, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsDeprecateAltClickEnabled() {
  return base::FeatureList::IsEnabled(kDeprecateAltClick);
}

BASE_FEATURE(kNotificationsIgnoreRequireInteraction,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsNotificationsIgnoreRequireInteractionEnabled() {
  return base::FeatureList::IsEnabled(kNotificationsIgnoreRequireInteraction);
}

#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_OZONE)
BASE_FEATURE(kOzoneBubblesUsePlatformWidgets, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether Wayland text-input-v3 protocol support is enabled.
BASE_FEATURE(kWaylandTextInputV3, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether Wayland session management protocol is enabled.
BASE_FEATURE(kWaylandSessionManagement, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether external begin frames are driven by Wayland frame callbacks.
BASE_FEATURE(kWaylandExternalBeginFrameSource,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the toolkit's text scaling factor (eg. GNOME's Large Text)
// only scales UI text on Wayland, instead of scaling the whole UI.
BASE_FEATURE(kWaylandTextScaleTextOnly, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_OZONE)

#if BUILDFLAG(IS_LINUX)
BASE_FEATURE(kGlobalShortcutsPortalPreferredTrigger,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// When enabled, the feature will query the OS for a default cursor size,
// to be used in determining the concrete object size of a custom cursor in
// blink. Currently enabled by default on Windows only.
// TODO(crbug.com/40845719) - Implement for other platforms.
BASE_FEATURE(kSystemCursorSizeSupported,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

bool IsSystemCursorSizeSupported() {
  return base::FeatureList::IsEnabled(kSystemCursorSizeSupported);
}

// When enabled, uses a WinEvent hook to track system cursor visibility
// changes. This is only available on Windows.
BASE_FEATURE(kUseCursorEventHook, base::FEATURE_DISABLED_BY_DEFAULT);

bool ShouldUseCursorEventHook() {
  return base::FeatureList::IsEnabled(kUseCursorEventHook);
}

// Allows system keyboard event capture via the keyboard lock API.
BASE_FEATURE(kSystemKeyboardLock, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables GPU rasterization for all UI drawing (where not blocklisted).
BASE_FEATURE(kUiGpuRasterization, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsUiGpuRasterizationEnabled() {
  return base::FeatureList::IsEnabled(kUiGpuRasterization);
}

// Enables scrolling with layers under ui using the ui::Compositor.
BASE_FEATURE(kUiCompositorScrollWithLayers,
// TODO(crbug.com/40471184): Use composited scrolling on all platforms.
#if BUILDFLAG(IS_APPLE)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// TODO(crbug.com/389771428): Switch the ui::Compositor to use
// cc::PropertyTrees and layer lists rather than layer trees.
BASE_FEATURE(kUiCompositorUsesLayerLists, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the use of a touch fling curve that is based on the behavior of
// native apps on Windows.
BASE_FEATURE(kExperimentalFlingAnimation,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

#if BUILDFLAG(IS_ANDROID)
// Whether to use the desktop scrolling behavior on Android. This is intended
// for desktop Android, though it's available everywhere.
BASE_FEATURE(kDesktopFlingCurveOnAndroid, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether to suppress legacy overscroll edge glow (OverscrollGlow) on Android.
// This is intended for desktop Android, where neither elastic stretch nor
// legacy shade should be shown.
BASE_FEATURE(kSuppressOverscrollGlow, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if !BUILDFLAG(IS_APPLE)
// Cached in Java as well, make sure defaults are updated together.
BASE_FEATURE(kElasticOverscroll,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else  // BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#endif

// Limits the scroll delta to the size of the scroller when scrolled using the
// mouse wheel only.
BASE_FEATURE(kLimitScrollDeltaToScrollerSize, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables focus follow follow cursor (sloppyfocus).
BASE_FEATURE(kFocusFollowsCursor, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDragDropOnlySynthesizeHttpOrHttpsUrlsFromText,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill-switch. Disabled text fields, menulists, checkboxes, and radios
// paint a translucent fill in dark mode (matching light mode) so a
// colored page background shows through. Disabled buttons and
// progress/slider tracks are unaffected. Disabling preserves the opaque
// dark-mode fills.
BASE_FEATURE(kDarkModeTranslucentDisabledControls,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables applying scroll railing in the renderer.
BASE_FEATURE(kApplyScrollRailingInRenderer, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_CHROMEOS)
bool IsImprovedKeyboardShortcutsEnabled() {
  // TODO(crbug.com/40203434): Remove this once kDeviceI18nShortcutsEnabled
  // policy is deprecated.
  if (::ui::ShortcutMappingPrefDelegate::IsInitialized()) {
    ::ui::ShortcutMappingPrefDelegate* instance =
        ::ui::ShortcutMappingPrefDelegate::GetInstance();
    if (instance && instance->IsDeviceEnterpriseManaged()) {
      return instance->IsI18nShortcutPrefEnabled();
    }
  }
  return true;
}

#endif  // BUILDFLAG(IS_CHROMEOS)

// Whether to enable new touch text editing features such as extra touch
// selection gestures and quick menu options. Planning to release for ChromeOS
// first, then possibly also enable some parts for other platforms later.
// TODO(b/262297017): Clean up after touch text editing redesign ships.
BASE_FEATURE(kTouchTextEditingRedesign,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

bool IsTouchTextEditingRedesignEnabled() {
  return base::FeatureList::IsEnabled(kTouchTextEditingRedesign);
}

// This feature enables drag and drop using touch input devices.
BASE_FEATURE(kTouchDragAndDrop,
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_LINUX)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

bool IsTouchDragAndDropEnabled() {
  static const bool touch_drag_and_drop_enabled =
      base::FeatureList::IsEnabled(kTouchDragAndDrop);
  return touch_drag_and_drop_enabled;
}

// Enables forced colors mode for web content.
BASE_FEATURE(kForcedColors, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsForcedColorsEnabled() {
  static const bool forced_colors_enabled =
      base::FeatureList::IsEnabled(features::kForcedColors);
  return forced_colors_enabled;
}

// Enables the eye-dropper in the refresh color-picker for Windows, Mac
// and Linux. This feature will be released for other platforms in later
// milestones.
BASE_FEATURE(kEyeDropper,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

bool IsEyeDropperEnabled() {
#if BUILDFLAG(IS_ANDROID)
  // On Android, the system EyeDropper API (Intent.ACTION_OPEN_EYE_DROPPER) is
  // only available starting in Android CinnamonBun (API level 37). Return
  // false on older Android versions to match
  // SetCustomizedRuntimeFeaturesFromCombinedArgs in runtime_features.cc, which
  // disables the blink runtime feature in order to prevent the IDL from being
  // registered.
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_CINNAMON_BUN) {
    return false;
  }
#endif
  return base::FeatureList::IsEnabled(features::kEyeDropper);
}

// Used to enable keyboard accessible tooltips in in-page content
// (i.e., inside Blink). See
// ::views::features::kKeyboardAccessibleTooltipInViews for
// keyboard-accessible tooltips in Views UI.
BASE_FEATURE(kKeyboardAccessibleTooltip, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsKeyboardAccessibleTooltipEnabled() {
  static const bool keyboard_accessible_tooltip_enabled =
      base::FeatureList::IsEnabled(features::kKeyboardAccessibleTooltip);
  return keyboard_accessible_tooltip_enabled;
}

BASE_FEATURE(kSynchronousPageFlipTesting, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsSynchronousPageFlipTestingEnabled() {
  return base::FeatureList::IsEnabled(kSynchronousPageFlipTesting);
}

BASE_FEATURE(kResamplingScrollEventsExperimentalPrediction,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kResampleScrollEventsLatency, base::FEATURE_DISABLED_BY_DEFAULT);

const char kResampleLatencyModeFixedMs[] = "fixed_ms";
const char kResampleLatencyModeFractional[] = "fractional";

const base::FeatureParam<std::string> kResampleLatencyModeParam(
    &kResampleScrollEventsLatency,
    "mode",
    kResampleLatencyModeFixedMs);

const base::FeatureParam<double>
    kResampleLatencyValueParam(&kResampleScrollEventsLatency, "value", -5.0);

const char kPredictorNameLsq[] = "lsq";
const char kPredictorNameKalman[] = "kalman";
const char kPredictorNameLinearFirst[] = "linear_first";
const char kPredictorNameLinearSecond[] = "linear_second";
const char kPredictorNameLinearResampling[] = "linear_resampling";
const char kPredictorNameEmpty[] = "empty";

const char kFilterNameEmpty[] = "empty_filter";
const char kFilterNameOneEuro[] = "one_euro_filter";

const char kPredictionTypeFramesBased[] = "frames";
const char kPredictionTypeDefaultFramesVariation1[] = "0.25";
const char kPredictionTypeDefaultFramesVariation2[] = "0.375";
const char kPredictionTypeDefaultFramesVariation3[] = "0.5";

BASE_FEATURE(kSwipeToMoveCursor, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUIDebugTools,
             "ui-debug-tools",
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsSwipeToMoveCursorEnabled() {
  static const bool enabled =
#if BUILDFLAG(IS_ANDROID)
      base::android::android_info::sdk_int() >=
      base::android::android_info::SDK_VERSION_R;
#else
      base::FeatureList::IsEnabled(kSwipeToMoveCursor) ||
      IsTouchTextEditingRedesignEnabled();
#endif
  return enabled;
}

BASE_FEATURE(kVariableRefreshRateAvailable, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnableVariableRefreshRate, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsVariableRefreshRateEnabled() {
  if (base::FeatureList::IsEnabled(kEnableVariableRefreshRateAlwaysOn)) {
    return true;
  }

  // Special default case for devices with inverted default behavior, indicated
  // by |kVariableRefreshRateAvailable|. If |kEnableVariableRefreshRate| is not
  // overridden, then VRR is enabled by default.
  if (!(base::FeatureList::GetInstance() &&
        base::FeatureList::GetInstance()->IsFeatureOverridden(
            kEnableVariableRefreshRate.name)) &&
      base::FeatureList::IsEnabled(kVariableRefreshRateAvailable)) {
    return true;
  }

  return base::FeatureList::IsEnabled(kEnableVariableRefreshRate);
}
BASE_FEATURE(kEnableVariableRefreshRateAlwaysOn,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsVariableRefreshRateAlwaysOn() {
  return base::FeatureList::IsEnabled(kEnableVariableRefreshRateAlwaysOn);
}

BASE_FEATURE(kBubbleMetricsApi, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kUseGammaContrastRegistrySettings,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

BASE_FEATURE(kBubbleFrameViewTitleIsHeading, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnableGestureBeginEndTypes,
#if !BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // !BUILDFLAG(IS_CHROMEOS)
);

BASE_FEATURE(kUseUtf8EncodingForSvgImage, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables copy bookmark and writes url format to clipboard with empty title.
BASE_FEATURE(kWriteBookmarkWithoutTitle, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, fullscreen window state is updated asynchronously.
BASE_FEATURE(kAsyncFullscreenWindowState, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, clipboard read APIs are non-blocking on UI thread.
BASE_FEATURE(kNonBlockingOsClipboardReads, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, all draw commands recorded on canvas are done in pixel aligned
// measurements. This also enables scaling of all elements in views and layers
// to be done via corner points. See https://crbug.com/720596 for details.
BASE_FEATURE(kEnablePixelCanvasRecording,
             "enable-pixel-canvas-recording",
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

bool IsPixelCanvasRecordingEnabled() {
  return base::FeatureList::IsEnabled(features::kEnablePixelCanvasRecording);
}

BASE_FEATURE(kHandleIMESpanChangesOnUpdateComposition,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsHandleIMESpanChangesOnUpdateCompositionEnabled() {
  return base::FeatureList::IsEnabled(
      features::kHandleIMESpanChangesOnUpdateComposition);
}

BASE_FEATURE(kTSFHonorAutocorrectOff, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsTSFHonorAutocorrectOffEnabled() {
  return base::FeatureList::IsEnabled(features::kTSFHonorAutocorrectOff);
}

BASE_FEATURE(kStringWidthCache, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseClipboardStrictVirtualFileCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAsyncVirtualFileExtraction, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kVirtualFileChunkedRead, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCompensateGestureScrollUpdateLatency,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_ANDROID)
);
BASE_FEATURE_PARAM(int,
                   kCompensationExpectedLatencyMs,
                   &kCompensateGestureScrollUpdateLatency,
                   "expected_latency_ms",
                   25);
BASE_FEATURE_PARAM(int,
                   kCompensationAcceptableLatencyMs,
                   &kCompensateGestureScrollUpdateLatency,
                   "acceptable_latency_ms",
                   50);

BASE_FEATURE(kDesktopGlowUp, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlassFrame, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool, kGlassExpandOnHoverEnabled, &kGlassFrame, true);
BASE_FEATURE_PARAM(bool, kGlassFrameEnabledByDefault, &kGlassFrame, true);

BASE_FEATURE(kRoundedIcons, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kWebUIRoundedIcons, base::FEATURE_ENABLED_BY_DEFAULT);

// Updates the default dark neutrals for the theme palette.
BASE_FEATURE(kChromeDarkNeutrals26,
#if !BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kDarkModeSurfaceTokens, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kUsePortalAccentColor, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Enables performance optimizations for theme changes, including caching
// ColorProviderKey, hierarchical theme observation, and coalescing updates.
BASE_FEATURE(kThemeChangeOptimization, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kThemeChangeOptimizationV2, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRemoveEnsureRFHVisibilityConsistent,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kColorIdCssStyleSheetOptimization,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kColorIdCssStyleSheetCache, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebUIVersionedColorsCss, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOmitNativeFrameOnShadowlessMenus,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, DesktopNativeWidgetTopLevelHandler observes the hosting
// top-level Widget via WidgetObserver (realigning the owned child window to
// (0, 0) on both moves and resizes, and clearing its Widget pointer in
// OnWidgetDestroying) instead of observing the Widget's aura::Window via
// WindowObserver (which only fires on resizes and clears the Widget pointer in
// OnWindowDestroying).
BASE_FEATURE(kChildWindowRealignedOnWidgetMove,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsGlassFrameEnabled() {
#if BUILDFLAG(IS_MAC)
  return base::mac::MacOSMajorVersion() >= 26 &&
         base::FeatureList::IsEnabled(kGlassFrame);
#else
  return false;
#endif
}

bool IsRoundedIconsEnabled() {
  return base::FeatureList::IsEnabled(kDesktopGlowUp) ||
         base::FeatureList::IsEnabled(kRoundedIcons);
}

bool IsWebUIRoundedIconsEnabled() {
  return base::FeatureList::IsEnabled(kWebUIRoundedIcons);
}

bool IsColorIdCssStyleSheetOptimizationEnabled() {
  return base::FeatureList::IsEnabled(kColorIdCssStyleSheetOptimization);
}

bool IsColorIdCssStyleSheetCacheEnabled() {
  return base::FeatureList::IsEnabled(kColorIdCssStyleSheetCache);
}

bool IsThemeChangeOptimizationV2Enabled() {
  return base::FeatureList::IsEnabled(kThemeChangeOptimizationV2);
}

}  // namespace features
