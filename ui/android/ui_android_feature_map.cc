// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/feature_map.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "ui/android/ui_android_features.h"
#include "ui/base/ui_base_features.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_android_feature_map_jni/UiAndroidFeatureMap_jni.h"

namespace ui {

namespace {

// Array of features exposed through the Java UiAndroidFeatureMap API.
const base::Feature* const kFeaturesExposedToJava[] = {
    &ui::kAndroidBookmarkDragExternalTargets,
    &ui::kAndroidPreserveStatusBarInsetsWhenUnfocused,
    &ui::kAndroidUnifiedKeyboardShortcuts,
    &ui::kAndroidUseCorrectDisplayWorkArea,
    &ui::kAndroidUseCorrectWindowBounds,
    &ui::kAndroidUseDisplayTopology,
    &ui::kAndroidWindowOcclusion,
    &ui::kBlockMouseEventsOnView,
    &ui::kBottomSheetRemeasureFix,
    &ui::kCachedGestureNavMetrics,
    &ui::kCheckIntentCallerPermission,
    &ui::kCheckLocalNetworkPermissionRevokedCompat,
    &ui::kClankStartupOptimizationsUiAndroid,
    &ui::kClipboardConfusedDeputyDefenseText,
    &ui::kClipboardConfusedDeputyDefenseImages,
    &ui::kClipboardConfusedDeputyDefenseFiles,
    &ui::kClipboardOversizedPayloadProvider,
    &ui::kConnectedDisplayDensityDebugLogs,
    &ui::kDisablePhotoPickerForVideoCapture,
    &ui::kDragDropRequiresUriPermissions,
    &ui::kDropDataProviderOwnershipCheck,
    &ui::kEdgeToEdgeUseRenderNode,
    &ui::kHasContentUri,
    &ui::kMaximumWindowForGestureNavDetection,
    &ui::kPointerLockMouseDensityCompensation,
    &ui::kPointerLockMouseScaling,
    &ui::kRefactorMinWidthContextOverride,
    &ui::kReportBottomOverscrolls,
    &ui::kRequireLeadingInTextViewWithLeading,
    &ui::kAndroidUpdateDisplayForContext,
    &ui::kSubmenuTypeOverride,
    &ui::kSupportKeyboard,
    &ui::kAndroidTouchpadOverscrollHistoryNavigation,
};

// static
base::android::FeatureMap* GetFeatureMap() {
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava);
  return kFeatureMap.get();
}

}  // namespace

static int64_t JNI_UiAndroidFeatureMap_GetNativeMap() {
  return reinterpret_cast<int64_t>(GetFeatureMap());
}

}  // namespace ui

DEFINE_JNI(UiAndroidFeatureMap)
