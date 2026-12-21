// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TRANSITIONS_ANIMATIONS_TAB_GRID_REDUCED_ANIMATION_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TRANSITIONS_ANIMATIONS_TAB_GRID_REDUCED_ANIMATION_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_transition_animation.h"

// The tab grid's reduce animation. Simply fades in and scales the animated view
// from the center of its content area.
@interface TabGridReducedAnimation : NSObject <TabGridTransitionAnimation>

// `sideInsets` are the left and right insets of the content area in
// `animatedView`: the vertical sidebar's column on a folded iPhone Duo, zero
// elsewhere. The column is masked out during the animation, so that the
// browser's vertical sidebar doesn't scale or fade with the content, and the
// scale is centered on the content area.
- (instancetype)initWithAnimatedView:(UIView*)animatedView
                      beingPresented:(BOOL)beingPresented
                          sideInsets:(UIEdgeInsets)sideInsets
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TRANSITIONS_ANIMATIONS_TAB_GRID_REDUCED_ANIMATION_H_
