// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_UI_TOOLBAR_MUTATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_UI_TOOLBAR_MUTATOR_H_

// Protocol for handling toolbar actions. The actions of the control buttons are
// in `ToolbarButtonsMutator`.
@protocol ToolbarMutator

// Exits fullscreen mode.
- (void)exitFullscreen;

// Called when the tab group indicator visibility is updated.
- (void)tabGroupIndicatorVisibilityUpdated:(BOOL)visible;

// Called when the height of the visible promo banner changes, for example
// with the preferred content size category.
- (void)bannerPromoHeightDidChange;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_UI_TOOLBAR_MUTATOR_H_
