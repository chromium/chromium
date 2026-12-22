// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_VIEWS_FEATURES_H_
#define UI_VIEWS_VIEWS_FEATURES_H_

#include "base/feature_list.h"
#include "build/build_config.h"
#include "ui/views/views_export.h"

namespace views::features {

// Please keep alphabetized.
VIEWS_EXPORT BASE_DECLARE_FEATURE(kAllowWindowCaptureExclusionInRemoteSessions);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kApplyInitialUrlToWebContents);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kDisableDragDropForUnneededWidgets);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kEnableInputProtection);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kEnableTouchDragCursorSync);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kKeyboardAccessibleTooltipInViews);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kLabelDefaultTooltipFastPath);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kSkipRedundantSetNativeThemeUpdate);
#if BUILDFLAG(IS_MAC)
VIEWS_EXPORT BASE_DECLARE_FEATURE(kMacActivateWidgetOnFocusRequest);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kNotifyCompositorOfSpaceVisibilityOnMacOs);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kNotifyCompositorOfWindowOcclusionOnMacOs);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kNotifyCompositorOfWindowVisibilityOnMacOs);
#endif
#if BUILDFLAG(IS_WIN)
VIEWS_EXPORT BASE_DECLARE_FEATURE(kSkipRedundantInitialDwmFrameExtension);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kSkipRedundantMaximizedFrameChange);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kSkipRedundantSendFrameChanged);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kSkipRedundantWindowActivation);
VIEWS_EXPORT BASE_DECLARE_FEATURE(kWaitForTouchMousePromotion);
#endif  // BUILDFLAG(IS_WIN)

}  // namespace views::features

#endif  // UI_VIEWS_VIEWS_FEATURES_H_
