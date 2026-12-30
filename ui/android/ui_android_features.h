// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_UI_ANDROID_FEATURES_H_
#define UI_ANDROID_UI_ANDROID_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "ui/android/ui_android_export.h"

namespace ui {

// Keep sorted!

// When disabled, drop targets outside bookmark surfaces (e.g. web contents,
// the omnibox, the tab strip) don't receive bookmark item and folder drags.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidBookmarkDragExternalTargets);

// Feature controlling whether or not HDR is enabled on Android.
// TODO(crbug.com/40263227): Leave this as a kill switch until Android U
// ships.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidHDR);

// Kill switch for keeping status bar insets visible in InsetObserver while
// Chrome's window is unfocused and another window (e.g. a translucent share
// sheet) has hidden the status bars.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(
    kAndroidPreserveStatusBarInsetsWhenUnfocused);

// Enables the unified C++ keyboard shortcut / accelerator pipeline on Android.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidUnifiedKeyboardShortcuts);

// Feature controlling how to compute work area on Android.
// TODO(crbug.com/372385871): Cleanup flag after investigating nothing is broken
// after changing the default behavior for
// availWidth/availHeight/availTop/availLeft.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidUseCorrectDisplayWorkArea);

// Use Android WindowManager's WindowMetrics as the data source for top-level
// browser window bounds in Blink.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidUseCorrectWindowBounds);

// Enables usage of the display topology API to obtain information about all
// displays.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidUseDisplayTopology);

// Enables using occlusion information from Android to save CPU and memory.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidWindowOcclusion);

// Guard changes to block mouse events on views.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kBlockMouseEventsOnView);

// Kill switch for redundant remeasuring in BottomSheetListViewBase.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kBottomSheetRemeasureFix);

// Guard the caching of WindowMetrics for gesture navigation detection.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kCachedGestureNavMetrics);

// When launching an intent, check whether the caller has the permission to
// access a URI before returning the result.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kCheckIntentCallerPermission);

// Kill switch for checking whether ACCESS_LOCAL_NETWORK is compat-revoked via
// AppOpsManager on Android 17+ when targeting SDK < 37 (crbug.com/579403238).
// TODO(https://crbug.com/583513077): Remove once targetSdkVersion 37 reaches
// Stable.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(
    kCheckLocalNetworkPermissionRevokedCompat);

// Enables Clank startup optimizations in //ui/android.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kClankStartupOptimizationsUiAndroid);

// Controls defense against Confused Deputy clipboard URI exfiltration.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kClipboardConfusedDeputyDefenseText);
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kClipboardConfusedDeputyDefenseImages);
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kClipboardConfusedDeputyDefenseFiles);

// Controls whether oversized text and HTML clipboard payloads are streamed
// across processes via ClipboardTextDataProvider on Android.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kClipboardOversizedPayloadProvider);

// Enables debug logging for connected display and density changes.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kConnectedDisplayDensityDebugLogs);

// Whether photo picker should be disabled for video capture.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kDisablePhotoPickerForVideoCapture);

// Ignores content URIs from external apps in drops unless the drop granted
// URI permissions, so the browser does not read them using its own permissions.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kDragDropRequiresUriPermissions);

// Verifies that the DropDataProvider ContentProvider authority belongs to the
// current app's UID before calling it and validates returned URIs.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kDropDataProviderOwnershipCheck);

// Kill switch that draws EdgeToEdgeBaseLayout inset regions into separate
// RenderNodes on hardware-accelerated canvases so Android HWUI can preserve
// transparent region hints for the layout's interior.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kEdgeToEdgeUseRenderNode);

// Whether to read ClipDescription.hasContentUri().
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kHasContentUri);

// Guard changes to use maximum window metrics for gesture navigation detection.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kMaximumWindowForGestureNavDetection);

// Kill switch for compensating captured relative mouse movement for display
// density by skipping DIP scaling in EventForwarder instead of applying a
// fixed 2.4x multiplier (crbug.com/567695649).
// TODO(crbug.com/567695649): Remove once the fix has shipped to stable.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kPointerLockMouseDensityCompensation);

// Scaling multiplier for captured physical mouse movement
// (crbug.com/490206349).
// See also crbug.com/567695649 for display density compensation.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kPointerLockMouseScaling);
inline constexpr base::FeatureParam<double> kPointerLockMouseScalingFactor{
    &kPointerLockMouseScaling, "factor", 1.0};

// Whether to enable the refactor of the smallestScreenWidthDp override.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kRefactorMinWidthContextOverride);

// Reports bottom overscrolls on the web page.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kReportBottomOverscrolls);

// Kill switch to turn off validation in TextViewWithLeading that requires a
// leading value to be configured.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kRequireLeadingInTextViewWithLeading);

// Update display for context on configuration changed and activity resumed.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kAndroidUpdateDisplayForContext);

// Overrides the pointer and screen space switching logic between flyout and
// drilldown submenus in hierarchical menus for testing.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kSubmenuTypeOverride);

// Kill switch to turn off new supportKeyabord method
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kSupportKeyboard);

// Enables the new Rust ETC1 decoder (used in tab thumbnails).
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kUseNewEtc1Decoder);

// Conducts a check to determine if the View is eligible to a Hit. This is a
// mitigation of when the prerendered view (hidden) somehow receives the touch
// event even though it is hidden, due to the ordering of the `children_` in
// `ViewAndroid`. Refer to crbug.com/442832509 for more details.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(kCheckHitEligibility);

// Enables touchpad overscroll for history navigation.
UI_ANDROID_EXPORT BASE_DECLARE_FEATURE(
    kAndroidTouchpadOverscrollHistoryNavigation);

}  // namespace ui

#endif  // UI_ANDROID_UI_ANDROID_FEATURES_H_
