// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_UI_VERTICAL_SIDEBAR_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_TOOLBAR_UI_VERTICAL_SIDEBAR_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/toolbar/ui/content_background_color_consumer.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_buttons_consumer.h"

@class LayoutGuideCenter;
@class ToolbarButtonActions;
@class ToolbarButtonFactory;

// Shows the toolbar's control buttons in the system vertical bar column (iPhone
// Duo folded): back and forward on top, and new tab and tab grid at the bottom.
// It also shows the assistant button, above new tab, while it's visible. The
// tools menu stays in the toolbar. With `kDuoVerticalSidebarPageColor`, the
// column is clear so the content shows through it, only the pills take touches,
// and the sidebar's style follows the content's background color so the pills
// and glyphs stay readable. It only expects `ToolbarButtonsConsumer` updates
// while active, as activating it loads its view.
// `ContentBackgroundColorConsumer` updates require
// `kDuoVerticalSidebarPageColor` (otherwise they hit a non-fatal `CHECK` and
// return early), may arrive before the view loads (and are applied on load),
// and set `overrideUserInterfaceStyle` — resetting to
// `UIUserInterfaceStyleUnspecified` (inheriting the ancestor style) for `nil`,
// dynamic light/dark, non-opaque (`alpha < 1`), or non-RGB colors.
@interface VerticalSidebarViewController
    : UIViewController <ContentBackgroundColorConsumer, ToolbarButtonsConsumer>

// The view, created on first access.
@property(nonatomic, strong) VerticalSidebarView* view;

// Whether the sidebar is shown. Becoming active, its buttons take the named
// layout guides of the toolbar's back, forward and tab grid buttons, and of the
// assistant button while it's shown
// (`kAppBarAssistantButtonGuide`), so the toolbars must have hidden theirs
// first. Becoming inactive, they release the ones they still have. Loads the
// view.
@property(nonatomic, assign, getter=isActive) BOOL active;

// Initializes with the factory of the buttons, their `actions`, and the
// `layoutGuideCenter` of their named layout guides. The sidebar also has the
// assistant button, while it's visible, as the App Bar does. `actions` isn't
// retained: the caller keeps it alive for as long as the buttons should act.
- (instancetype)initWithButtonFactory:(ToolbarButtonFactory*)buttonFactory
                              actions:(ToolbarButtonActions*)actions
                    layoutGuideCenter:(LayoutGuideCenter*)layoutGuideCenter
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_UI_VERTICAL_SIDEBAR_VIEW_CONTROLLER_H_
