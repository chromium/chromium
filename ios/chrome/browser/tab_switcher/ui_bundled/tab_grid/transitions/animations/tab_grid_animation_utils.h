// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TRANSITIONS_ANIMATIONS_TAB_GRID_ANIMATION_UTILS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TRANSITIONS_ANIMATIONS_TAB_GRID_ANIMATION_UTILS_H_

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

// Creates and returns a CAShapeLayer mask with a rectangular path matching the
// provided `frame`.
CAShapeLayer* CreateTabGridAnimationMaskWithFrame(CGRect frame);

// Creates and returns a UIBezierPath for a rounded rectangle matching the
// content rect of `frame` (see `TabGridAnimationContentRect`), inset vertically
// by `top_inset` and `bottom_inset`. With columns, it can be animated to and
// from `TabGridAnimationContentPath` with the same `side_insets`.
UIBezierPath* CreateTabGridAnimationRoundedRectPathWithInsets(
    CGRect frame,
    UIEdgeInsets side_insets,
    CGFloat bottom_inset,
    CGFloat top_inset,
    CGFloat corner_radius);

// Creates and returns a UIView with a background color matching `is_incognito`.
UIView* CreateTabGridAnimationBackgroundView(bool is_incognito);

// Creates a background view for a toolbar snapshot, adds the snapshot to it,
// and positions it within the animated view, at `origin_x` (the left edge of
// the content area, as the snapshots only cover the content area's width).
UIView* CreateToolbarSnapshotBackgroundView(UIView* snapshot_view,
                                            UIView* animated_view,
                                            BOOL is_incognito,
                                            BOOL align_to_bottom,
                                            CGRect reference_frame,
                                            CGFloat origin_x);

// Returns whether `side_insets` has a vertical sidebar column on either side.
bool TabGridAnimationHasColumns(UIEdgeInsets side_insets);

// Returns `bounds` without the `side_insets` columns. On a folded iPhone Duo,
// the columns hold the vertical sidebar, which must stay still during the
// transition: only the returned content area is zoomed.
CGRect TabGridAnimationContentRect(CGRect bounds, UIEdgeInsets side_insets);

// Returns the frame of a content snapshot of `snapshot_width`, at `top` with
// `height`: over `full_width` when the snapshot spans the vertical sidebar's
// columns (wider than `content_rect` and matching `full_width`, e.g. the NTP's)
// so that it keeps its scale while the mask hides the columns, and over
// `content_rect` otherwise (including snapshots from wider layouts such as
// unfolded or landscape).
CGRect TabGridAnimationSnapshotFrame(CGRect content_rect,
                                     CGFloat full_width,
                                     CGFloat snapshot_width,
                                     CGFloat top,
                                     CGFloat height);

// Returns a path for the content rect of `bounds` (see
// `TabGridAnimationContentRect`), rounded with `corner_radius`. The corners
// next to a column are interior corners, so they stay square. With columns, it
// can be animated to and from `CreateTabGridAnimationRoundedRectPathWithInsets`
// with the same `side_insets`.
UIBezierPath* TabGridAnimationContentPath(CGRect bounds,
                                          UIEdgeInsets side_insets,
                                          CGFloat corner_radius);

// Adds a blur view with `effect` below `animated_view`, covering its superview
// except the `side_insets` columns, so that the tab grid's vertical sidebar
// isn't blurred. Returns nil when Reduce Transparency is enabled.
UIVisualEffectView* AddTabGridAnimationBlurView(UIView* animated_view,
                                                UIVisualEffect* effect,
                                                UIEdgeInsets side_insets);

// Calculates the relative center of `frame` within `view` and sets it as the
// `anchorPoint` for `view.layer`.
void SetAnchorPointToFrameCenter(UIView* view, CGRect frame);

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TRANSITIONS_ANIMATIONS_TAB_GRID_ANIMATION_UTILS_H_
