// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"

#import "ios/chrome/browser/shared/public/features/features.h"

#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1

namespace {

// Whether the vertical bar should be disabled for `traits`. Only iPhone Duo
// opts out; other devices keep the system default. Only regular widths opt
// out, so the transient unspecified size class during view loading doesn't
// toggle the behavior (UIKit asks for it to be a stable choice).
bool ShouldDisableVerticalBar(UITraitCollection* traits) {
  return IsDuoVerticalBarSupported() &&
         traits.horizontalSizeClass == UIUserInterfaceSizeClassRegular;
}

}  // namespace

UIVerticalBarBehavior PreferredVerticalBarBehavior(UITraitCollection* traits) {
  return ShouldDisableVerticalBar(traits) ? UIVerticalBarBehaviorDisabled
                                          : UIVerticalBarBehaviorAutomatic;
}

#endif

namespace {

// Whether `ScopedDuoVerticalBarSupportedForTesting` forces the support.
bool g_duo_vertical_bar_supported_for_testing = false;

// The frame that `ScopedVerticalBarColumnFrameForTesting` makes
// `VerticalBarColumnFrame()` return, if any.
std::optional<CGRect> g_vertical_bar_column_frame_for_testing;

}  // namespace

bool IsDuoVerticalBarSupported() {
  if (g_duo_vertical_bar_supported_for_testing) {
    return true;
  }
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
  if (@available(iOS 27.1, *)) {
    // The device never changes, and this runs on hot paths (e.g. on every
    // fullscreen progress update).
    // TODO(crbug.com/585252907): Replace `IsDuoDevice()` with the UIKit hinge
    // API once the iOS 27.3 SDK is used.
    static const bool is_duo_device = IsDuoDevice();
    return is_duo_device;
  }
#endif
  return false;
}

ScopedDuoVerticalBarSupportedForTesting::
    ScopedDuoVerticalBarSupportedForTesting()
    : previous_supported_for_testing_(
          g_duo_vertical_bar_supported_for_testing) {
  g_duo_vertical_bar_supported_for_testing = true;
}

ScopedDuoVerticalBarSupportedForTesting::
    ~ScopedDuoVerticalBarSupportedForTesting() {
  g_duo_vertical_bar_supported_for_testing = previous_supported_for_testing_;
}

bool IsDuoFoldedLayout(UITraitCollection* traits) {
  return IsDuoVerticalBarSupported() &&
         traits.horizontalSizeClass != UIUserInterfaceSizeClassRegular;
}

bool IsVerticalBarActive(UITraitCollection* traits) {
  // `verticalBarEdge` only updates once UIKit re-queries the root after a trait
  // change, so also check the layout the root asks the bar for.
  if (!IsDuoFoldedLayout(traits)) {
    return false;
  }
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
  if (@available(iOS 27.1, *)) {
    return traits.verticalBarEdge != UIVerticalBarEdgeUnspecified;
  }
#endif
  return false;
}

CGRect VerticalBarColumnFrameForSafeArea(CGRect bounds,
                                         UIEdgeInsets safe_area_insets) {
  // Pick the side from the insets rather than from `verticalBarEdge` and the
  // layout direction: the column follows the device's geometry, and only one
  // side gets the column's inset.
  bool on_right = safe_area_insets.right >= safe_area_insets.left;
  CGFloat width = on_right ? safe_area_insets.right : safe_area_insets.left;
  if (width <= 0 || CGRectIsEmpty(bounds)) {
    return CGRectNull;
  }
  CGFloat x = on_right ? CGRectGetMaxX(bounds) - width : CGRectGetMinX(bounds);
  return CGRectMake(x, CGRectGetMinY(bounds), width, CGRectGetHeight(bounds));
}

CGRect VerticalBarColumnFrame(UIView* view) {
  if (g_vertical_bar_column_frame_for_testing) {
    return *g_vertical_bar_column_frame_for_testing;
  }
  if (!IsVerticalBarActive(view.traitCollection)) {
    return CGRectNull;
  }
  return VerticalBarColumnFrameForSafeArea(view.bounds, view.safeAreaInsets);
}

ScopedVerticalBarColumnFrameForTesting::ScopedVerticalBarColumnFrameForTesting(
    CGRect frame)
    : previous_frame_for_testing_(g_vertical_bar_column_frame_for_testing) {
  g_vertical_bar_column_frame_for_testing = frame;
}

ScopedVerticalBarColumnFrameForTesting::
    ~ScopedVerticalBarColumnFrameForTesting() {
  g_vertical_bar_column_frame_for_testing = previous_frame_for_testing_;
}

void ScopedVerticalBarColumnFrameForTesting::SetFrame(CGRect frame) {
  g_vertical_bar_column_frame_for_testing = frame;
}

UIEdgeInsets VerticalBarColumnInsetsForFrame(CGRect bounds, CGRect column) {
  UIEdgeInsets insets = UIEdgeInsetsZero;
  if (CGRectIsNull(column)) {
    return insets;
  }
  if (CGRectGetMinX(column) > CGRectGetMinX(bounds)) {
    insets.right = CGRectGetWidth(column);
  } else {
    insets.left = CGRectGetWidth(column);
  }
  return insets;
}

void UpdateVerticalBarConfiguration(UIViewController* view_controller) {
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
  if (@available(iOS 27.1, *)) {
    [view_controller setNeedsUpdateOfVerticalBarConfiguration];
  }
#endif
}
