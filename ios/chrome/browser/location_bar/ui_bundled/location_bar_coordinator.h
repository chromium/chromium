// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LOCATION_BAR_UI_BUNDLED_LOCATION_BAR_COORDINATOR_H_
#define IOS_CHROME_BROWSER_LOCATION_BAR_UI_BUNDLED_LOCATION_BAR_COORDINATOR_H_

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_commands.h"
#import "ios/chrome/browser/shared/public/commands/location_bar_badge_commands.h"

@protocol BrowserCoordinatorCommands;
@class LocationBarCoordinator;
@protocol LocationBarContentSizeDelegate;
@protocol ReaderModeChipCommands;

// Location bar coordinator.
@interface LocationBarCoordinator
    : ChromeCoordinator <ContextualPanelEntrypointCommands,
                         LocationBarBadgeCommands>

// View controller containing the omnibox.
@property(nonatomic, strong, readonly)
    UIViewController* locationBarViewController;

// The layout guide constrained to the steady view. Only available when non-text
// only.
@property(nonatomic, readonly) UILayoutGuide* steadyViewLayoutGuide;

// Handler for Reader Mode chip commands.
@property(nonatomic, readonly) id<ReaderModeChipCommands> readerModeChipHandler;

// Delegate notified when the content displayed by the location bar changed, as
// this changes the width the location bar needs. Can be set before or after
// `start`.
@property(nonatomic, weak) id<LocationBarContentSizeDelegate>
    contentSizeDelegate;

// Initializes this Coordinator with its `browser` and whether it is text-only.
- (instancetype)initWithBrowser:(Browser*)browser
                       textOnly:(BOOL)textOnly NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithBrowser:(Browser*)browser;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Moves the focus of VoiceOver to the steady view.
- (void)focusOmniboxForVoiceOver;

// Sets whether Lens overlay is currently visible.
- (void)setLensOverlayVisible:(BOOL)lensOverlayVisible;

// Sets whether this location bar is active or not.
- (void)setLocationBarActive:(BOOL)active;

// Makes `kShareButtonGuide` reference the omnibox's share button if it shows
// one, e.g. after the toolbars hid theirs, which released the guide.
- (void)updateShareButtonGuide;

// Sets whether the location bar is at the top or bottom position.
- (void)setTopPosition:(BOOL)topPosition;

// Highlights or un-highlights the entry point for page action menu.
- (void)togglePageActionMenuEntryPointHighlight:(BOOL)highlight;

// Creates a visual copy of the location bar steady view.
- (UIView*)locationBarSteadyViewVisualCopy;

@end

#endif  // IOS_CHROME_BROWSER_LOCATION_BAR_UI_BUNDLED_LOCATION_BAR_COORDINATOR_H_
