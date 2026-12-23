// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_APP_BAR_UI_APP_BAR_CONSUMER_H_
#define IOS_CHROME_BROWSER_APP_BAR_UI_APP_BAR_CONSUMER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"

// The types of button for which a menu can be provided.
typedef NS_ENUM(NSUInteger, AppBarButtonType) {
  AppBarButtonTypeAssistant,
  AppBarButtonTypeNewTab,
  AppBarButtonTypeTabGrid,
  AppBarButtonTypeBack,
  AppBarButtonTypeForward,
};

// Consumer of the app bar.
@protocol AppBarConsumer <NSObject>

// Updates the tab count displayed in the app bar.
- (void)updateTabCount:(NSUInteger)count;

// Sets whether the tab grid is visible or not.
- (void)setTabGridVisible:(BOOL)tabGridVisible;

// Sets whether the tab groups page in the tab grid is visible.
- (void)setTabGroupsPageVisible:(BOOL)tabGroupsPageVisible;

// Sets whether a tab group is being shown in the tab grid.
- (void)setTabGroupVisible:(BOOL)tabGroupVisible;

// Sets whether the active webstate is in a tab group.
- (void)setInTabGroup:(BOOL)inTabGroup;

// Sets the context menu for the App Bar button with `buttonType`.
- (void)setMenu:(UIMenu*)menu forButtonType:(AppBarButtonType)buttonType;

// Enables or disables the buttons.
- (void)setButtonsEnabled:(BOOL)enabled;

// Sets the assistant button state, whether it is highlighted, and whether it is
// enabled.
- (void)setAssistantButtonState:(AppBarAssistantButtonState)state
                    highlighted:(BOOL)highlighted
                        enabled:(BOOL)enabled
                         avatar:(UIImage*)avatar
                       signedIn:(BOOL)signedIn;

// Sets whether the incognito mode is active.
- (void)setIncognito:(BOOL)incognito;

// Sets whether the current page is the NTP and if it is the Start Surface.
- (void)setNTPVisible:(BOOL)ntpVisible isStartSurface:(BOOL)isStartSurface;

// Sets whether forward and back navigations are allowed on the current web
// page.
- (void)setCanNavigateBack:(BOOL)canNavigateBack
                   forward:(BOOL)canNavigateForward;

// Sets whether the active tab is currently controlled by the actor.
- (void)setActorControlled:(BOOL)actorControlled;

// Stores `state` across assistant button changes and shows it only in `kAsk`.
- (void)setGeminiTaskIndicatorState:(AppBarGeminiTaskIndicatorState)state;

@end

#endif  // IOS_CHROME_BROWSER_APP_BAR_UI_APP_BAR_CONSUMER_H_
