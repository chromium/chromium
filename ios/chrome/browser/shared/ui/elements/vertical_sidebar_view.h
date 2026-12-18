// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_VERTICAL_SIDEBAR_VIEW_H_
#define IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_VERTICAL_SIDEBAR_VIEW_H_

#import <UIKit/UIKit.h>

// How a `VerticalSidebarView` handles touches outside its pills.
enum class VerticalSidebarTouchMode {
  // Only the pills take touches: the others go to the views under the column
  // (e.g. the tab grid's scroll view).
  kPillsOnly,
  // The whole column takes touches, for an owner that covers content that
  // mustn't get touches through it (e.g. web content under the column), except
  // along its outer edge, so that edge swipes starting at the screen edge reach
  // that content. Hit testing can't tell an edge swipe from other touches, so
  // the others in the strip reach that content too (e.g. vertical drags scroll
  // a web page, which is laid out beside the column).
  kAllButOuterEdge,
};

// A full-height column of glass pills, drawn in the system vertical bar column
// (iPhone Duo folded). Each group of views is drawn as one pill; the views are
// laid out as fixed-size cells, top to bottom. A 1pt separator runs along
// the inner edge, facing the content. Its `touchMode` decides which touches
// outside the pills it takes. Sized by its frame only.
@interface VerticalSidebarView : UIView

// The column's outer edge, i.e. the screen edge it's on: `UIRectEdgeLeft` or
// `UIRectEdgeRight` (the default). Set by the owner, which knows where it
// placed the column. The pills sit on the system's bar axis next to this edge,
// and the separator runs along the opposite one.
@property(nonatomic, assign) UIRectEdge outerEdge;

// How the column handles touches outside its pills.
@property(nonatomic, assign, readonly) VerticalSidebarTouchMode touchMode;

// Whether the 1pt separator along the inner edge is hidden. Defaults to NO.
@property(nonatomic, assign, getter=isSeparatorHidden) BOOL separatorHidden;

- (instancetype)initWithFrame:(CGRect)frame
                    touchMode:(VerticalSidebarTouchMode)touchMode
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithFrame:(CGRect)frame NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;
- (instancetype)init NS_UNAVAILABLE;

// Sets the pill groups. `topGroups` stack down from the top of the column's
// area free of system obstructions (e.g. below the vertical status bar);
// `bottomGroups` stack up from its bottom (e.g. above the camera), the last
// group closest to the bottom. Empty groups are skipped.
//
// That area is about 360pt tall in folded landscape, enough for up to 6 views
// in up to 3 pills. Pills that don't fit extend past it, over the status bar
// or the camera, but stay in the column and never overlap.
//
// About the views:
// - Give the sidebar views dedicated to it, each in only one group. It keeps
//   them, so update them (state, visibility) in place.
// - Each view keeps its own size, so it must have one (intrinsic or
//   constrained). It's centered in a cell, which keeps its place when the view
//   is hidden.
// - Touches anywhere in a view's cell go to that view.
// - Setting new groups replaces the previous pills and their views.
- (void)setTopGroups:(NSArray<NSArray<UIView*>*>*)topGroups
        bottomGroups:(NSArray<NSArray<UIView*>*>*)bottomGroups;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_VERTICAL_SIDEBAR_VIEW_H_
