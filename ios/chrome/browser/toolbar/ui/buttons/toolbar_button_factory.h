// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_UI_BUTTONS_TOOLBAR_BUTTON_FACTORY_H_
#define IOS_CHROME_BROWSER_TOOLBAR_UI_BUTTONS_TOOLBAR_BUTTON_FACTORY_H_

#import <UIKit/UIKit.h>

@protocol GeminiCommands;
@class ToolbarButton;
@class ToolbarTabGridBadgeButton;

// Factory for creating toolbar buttons.
@interface ToolbarButtonFactory : NSObject

// Handler for Gemini commands.
@property(nonatomic, weak) id<GeminiCommands> geminiHandler;

// Initializer for this factory in `incognito`, making buttons with symbols of
// `symbolPointSize` (except `-makeTabGridButton`, which keeps
// `ToolbarTabGridBadgeButton`'s fixed 23pt/24pt symbol size).
- (instancetype)initWithIncognito:(BOOL)incognito
                  symbolPointSize:(CGFloat)symbolPointSize
    NS_DESIGNATED_INITIALIZER;

// Initializer for this factory in `incognito`, making buttons with the
// toolbar's symbol size.
- (instancetype)initWithIncognito:(BOOL)incognito;
- (instancetype)init NS_UNAVAILABLE;

// Creates a back button.
- (ToolbarButton*)makeBackButton;

// Creates a forward button.
- (ToolbarButton*)makeForwardButton;

// Creates a reload button.
- (ToolbarButton*)makeReloadButton;

// Creates a stop button.
- (ToolbarButton*)makeStopButton;

// Creates a share button.
- (ToolbarButton*)makeShareButton;

// Creates a tab grid button.
- (ToolbarTabGridBadgeButton*)makeTabGridButton;

// Creates an assistant button.
- (ToolbarButton*)makeAssistantButton;

// Creates a tools menu button.
- (ToolbarButton*)makeToolsMenuButton;

// Creates the vertical sidebar's new tab button. It shows a plain plus in
// every layout, matching the sidebar spec.
- (ToolbarButton*)makeNewTabButton;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_UI_BUTTONS_TOOLBAR_BUTTON_FACTORY_H_
