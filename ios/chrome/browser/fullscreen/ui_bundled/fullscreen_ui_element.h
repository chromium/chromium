// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_FULLSCREEN_UI_ELEMENT_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_FULLSCREEN_UI_ELEMENT_H_

#import <UIKit/UIKit.h>

// UI elements that need to react to Fullscreen events should conform to this
// protocol to react to changes in Fullscreen state.
@protocol FullscreenUIElement <NSObject>

// Tells the UI to update its state for `progress`.  A fullscreen `progress`
// value denotes that the toolbar should be completely visible, and a `progress`
// value of 0.0 denotes that the toolbar should be completely hidden.
//
// This selector is called for every scroll offset, it's not optional, as
// checking `-respondsToSelector:` for every FullscreenUIElement at every scroll
// offset can introduce performance issues.
//
// If the implementation of this selector uses batched layout updates (e.g.
// updating the UI in `-layoutSubviews` or by updating constraints), then a
// layout pass should be forced using `-setNeedsLayout` and `-layoutIfNeeded`.
// This will ensure that the layout is updated for each scroll position rather
// than batching multiple fullscreen progress updates together.
- (void)updateForFullscreenProgress:(CGFloat)progress;

@end

#endif  // IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_FULLSCREEN_UI_ELEMENT_H_
