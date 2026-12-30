// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/ui_android_features.h"

#include "base/feature_list.h"

namespace ui {

BASE_FEATURE(kAndroidBookmarkDragExternalTargets,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidHDR, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidPreserveStatusBarInsetsWhenUnfocused,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidUnifiedKeyboardShortcuts,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidUseCorrectDisplayWorkArea,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidUseCorrectWindowBounds, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidUseDisplayTopology, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidWindowOcclusion, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBlockMouseEventsOnView, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kBottomSheetRemeasureFix, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCachedGestureNavMetrics, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCheckIntentCallerPermission, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCheckLocalNetworkPermissionRevokedCompat,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClankStartupOptimizationsUiAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClipboardConfusedDeputyDefenseText,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kClipboardConfusedDeputyDefenseImages,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kClipboardConfusedDeputyDefenseFiles,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kClipboardOversizedPayloadProvider,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kConnectedDisplayDensityDebugLogs,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDisablePhotoPickerForVideoCapture,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDragDropRequiresUriPermissions, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDropDataProviderOwnershipCheck, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEdgeToEdgeUseRenderNode, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kHasContentUri, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kMaximumWindowForGestureNavDetection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPointerLockMouseDensityCompensation,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPointerLockMouseScaling, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRefactorMinWidthContextOverride,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kReportBottomOverscrolls, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRequireLeadingInTextViewWithLeading,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidUpdateDisplayForContext, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSubmenuTypeOverride, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSupportKeyboard, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseNewEtc1Decoder, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCheckHitEligibility, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidTouchpadOverscrollHistoryNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace ui
