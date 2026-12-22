// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/views_features.h"

#include "base/feature_list.h"
#include "build/build_config.h"

namespace views::features {

// Please keep alphabetized.

// When enabled, the screen capture exclusion feature (such as
// SetExcludeFromScreenCapture) is allowed even when running inside a remote
// session. By default, it is disabled to prevent excluded windows (such as
// Picture-in-Picture) from being completely hidden from the remote user's
// local view of that remote session.
BASE_FEATURE(kAllowWindowCaptureExclusionInRemoteSessions,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Used to apply the initial URL to the WebContents in WebView. This is a kill
// switch for this new logic, see crbug.com/456058558.
// TODO(https://crbug.com/456058558): Remove this flag once the feature becomes
// stable.
BASE_FEATURE(kApplyInitialUrlToWebContents, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, drag and drop is only enabled for widgets that accept drag and
// drop and require drag and drop support (e.g. not tooltips, popups, or
// widgets where accept_events is false).
BASE_FEATURE(kDisableDragDropForUnneededWidgets,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables input protection by blocking interaction with views that are
// currently or were recently obscured by always-on-top windows, and prevents
// unintended events on security-sensitive UI that appears and activates
// unexpectedly."
BASE_FEATURE(kEnableInputProtection, base::FEATURE_DISABLED_BY_DEFAULT);

// If mouse cursor is over different window Windows will not start a Drag
// and drop. This feature moves the cursor to the location of a touch on
// press-down so that by the time a Drag and drop is started, the cursor will
// already be inside the window. This is a kill switch for this new logic, see
// crbug.com/370856871.
BASE_FEATURE(kEnableTouchDragCursorSync, base::FEATURE_ENABLED_BY_DEFAULT);

// Used to enable keyboard-accessible tooltips in Views UI, as opposed
// to kKeyboardAccessibleTooltip in //ui/base/ui_base_features.cc.
BASE_FEATURE(kKeyboardAccessibleTooltipInViews,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, views::Label avoids computing the size of its text (which
// requires expensive text shaping) to determine whether its default tooltip
// should be shown, when the answer is known without it (empty or obscured
// text, or zero content width, typically because the label hasn't been laid
// out yet).
BASE_FEATURE(kLabelDefaultTooltipFastPath, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, `Widget::SetNativeTheme()` skips triggering a redundant
// `ThemeChanged()` pass if the widget's effective `NativeTheme` did not change.
// TODO(crbug.com/40280130): Remove this flag once the behavior is stable.
BASE_FEATURE(kSkipRedundantSetNativeThemeUpdate,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_MAC)
// When enabled, focusing a View in an inactive Widget makes the Widget's window
// key (i.e. activates it), matching the behavior on other platforms. This is a
// kill switch, see crbug.com/40486728.
// TODO(crbug.com/40486728): Remove this flag once the behavior is stable.
BASE_FEATURE(kMacActivateWidgetOnFocusRequest,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, tell the browser compositor when the window is on an inactive
// space, to allow it to reclaim resources. Should be enabled alongside
// `features::kDetectSpaceChangeViaOcclusion` so that windows become visible
// immediately during interactive space swipe gestures.
BASE_FEATURE(kNotifyCompositorOfSpaceVisibilityOnMacOs,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, tell the browser compositor when the window is fully occluded
// (covered by other windows), to allow it to reclaim resources. The occlusion
// state comes from `WindowOcclusionCheckerMac` for tracked top-level windows.
// Becoming occluded is debounced; becoming visible again takes effect
// immediately.
BASE_FEATURE(kNotifyCompositorOfWindowOcclusionOnMacOs,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, tell the browser compositor when the window is hidden, to allow
// it to reclaim resources.
BASE_FEATURE(kNotifyCompositorOfWindowVisibilityOnMacOs,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_WIN)
// When enabled, `HWNDMessageHandler::OnCreate()` seeds empty DWM frame insets
// for non-translucent windows to skip the first zero-inset
// `DwmExtendFrameIntoClientArea()` call.
BASE_FEATURE(kSkipRedundantInitialDwmFrameExtension,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, HWNDMessageHandler skips the frame change that updates
// auto-hide taskbar adjustments of a maximized window on display and work area
// changes, when the adjustments are already up-to-date.
BASE_FEATURE(kSkipRedundantMaximizedFrameChange,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, HWNDMessageHandler skips redundant SendFrameChanged() calls and
// no-op HandleClientSizeChanged() notifications.
BASE_FEATURE(kSkipRedundantSendFrameChanged, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, HWNDMessageHandler::Activate() skips SetWindowPos() and
// SetForegroundWindow() when an unminimized, unowned window is already the
// active foreground window and at the top of its z-order band.
BASE_FEATURE(kSkipRedundantWindowActivation, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, `HWNDMessageHandler::RunMoveLoop()` flushes any in-flight
// primary pointer update and peeks for Windows touch-to-mouse promotion before
// entering `SC_MOVE` during touch-initiated drags. This is a kill switch for
// crbug.com/592712070.
// TODO(crbug.com/592712070): Remove once verified stable.
BASE_FEATURE(kWaitForTouchMousePromotion, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

}  // namespace views::features
