// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_UI_UTIL_VERTICAL_BAR_UTIL_H_
#define IOS_CHROME_BROWSER_SHARED_UI_UTIL_VERTICAL_BAR_UTIL_H_

#import <UIKit/UIKit.h>

#import <optional>

// Helpers for the system vertical bar (iOS 27.1+, iPhone Duo folded posture).
// Builds against an older SDK compile the vertical bar out, so callers that
// use the iOS 27.1 types must guard with
// `#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >=
// __IPHONE_27_1`.

#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
// Returns the vertical bar behavior a window root prefers for `traits`. On
// iPhone Duo the bar is kept for horizontally compact layouts (folded) and
// disabled for regular widths (unfolded, where Chrome uses horizontal
// toolbars). Other devices keep the system default.
UIVerticalBarBehavior PreferredVerticalBarBehavior(UITraitCollection* traits)
    API_AVAILABLE(ios(27.1));
#endif

// Returns whether Chrome adapts its layout to iPhone Duo postures: an iPhone
// Duo on iOS 27.1+, in a build with the iOS 27.1 SDK. Unlike
// `IsVerticalBarActive()`, doesn't depend on traits or the current posture.
// Cheap enough for hot paths.
bool IsDuoVerticalBarSupported();

// Makes `IsDuoVerticalBarSupported()` return true while in scope, so that the
// iPhone Duo layout (e.g. the vertical sidebar) can be tested on any device.
class ScopedDuoVerticalBarSupportedForTesting {
 public:
  ScopedDuoVerticalBarSupportedForTesting();
  ~ScopedDuoVerticalBarSupportedForTesting();
  ScopedDuoVerticalBarSupportedForTesting(
      const ScopedDuoVerticalBarSupportedForTesting&) = delete;
  ScopedDuoVerticalBarSupportedForTesting& operator=(
      const ScopedDuoVerticalBarSupportedForTesting&) = delete;

 private:
  const bool previous_supported_for_testing_;
};

// Returns whether Chrome uses its iPhone Duo folded layout for `traits`: the
// window root asks for the vertical bar, the vertical sidebar replaces the App
// Bar and hosts the toolbar buttons. True on a supported iPhone Duo outside of
// regular widths. Unlike `IsVerticalBarActive()`, doesn't wait for the system
// to reserve the column, so it doesn't lag behind trait changes.
bool IsDuoFoldedLayout(UITraitCollection* traits);

// Returns whether the system vertical bar column is active for `traits`: in the
// iPhone Duo folded layout, once the system reserved the column.
bool IsVerticalBarActive(UITraitCollection* traits);

// Returns the frame of a vertical bar column in `bounds` given
// `safe_area_insets`: the full-height strip covered by the larger of the left
// and right insets (the right one when equal). Returns `CGRectNull` when both
// are 0, or when `bounds` is empty (e.g. before the first layout).
CGRect VerticalBarColumnFrameForSafeArea(CGRect bounds,
                                         UIEdgeInsets safe_area_insets);

// Returns the frame of the active system vertical bar column in `view`'s
// coordinates: the full-height strip covered by the larger of the left and
// right safe area insets. Returns `CGRectNull` when the vertical bar isn't
// active, when `view` has no left or right safe area inset yet, or when its
// bounds are empty (e.g. before the first layout).
CGRect VerticalBarColumnFrame(UIView* view);

// Makes `VerticalBarColumnFrame()` return a given frame, `CGRectNull` for no
// column, while in scope, so that layouts around the column can be tested on
// any device: the system only reserves it on a folded iPhone Duo.
class ScopedVerticalBarColumnFrameForTesting {
 public:
  explicit ScopedVerticalBarColumnFrameForTesting(CGRect frame = CGRectNull);
  ~ScopedVerticalBarColumnFrameForTesting();
  ScopedVerticalBarColumnFrameForTesting(
      const ScopedVerticalBarColumnFrameForTesting&) = delete;
  ScopedVerticalBarColumnFrameForTesting& operator=(
      const ScopedVerticalBarColumnFrameForTesting&) = delete;

  // Changes the frame that `VerticalBarColumnFrame()` returns.
  void SetFrame(CGRect frame);

 private:
  const std::optional<CGRect> previous_frame_for_testing_;
};

// Returns the left and right insets that keep content in `bounds` out of a
// vertical bar column at `column`, in the same coordinates. Returns
// `UIEdgeInsetsZero` when `column` is `CGRectNull`.
UIEdgeInsets VerticalBarColumnInsetsForFrame(CGRect bounds, CGRect column);

// Asks UIKit to re-query `view_controller`'s vertical bar preference after a
// change that affects it. No-op when the vertical bar API is unavailable.
void UpdateVerticalBarConfiguration(UIViewController* view_controller);

#endif  // IOS_CHROME_BROWSER_SHARED_UI_UTIL_VERTICAL_BAR_UTIL_H_
