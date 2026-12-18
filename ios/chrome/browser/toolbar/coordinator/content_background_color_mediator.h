// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_CONTENT_BACKGROUND_COLOR_MEDIATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_CONTENT_BACKGROUND_COLOR_MEDIATOR_H_

#import <UIKit/UIKit.h>

@protocol ContentBackgroundColorConsumer;
class WebStateList;

// Works out the background color of the content shown for the active WebState
// of a Browser: the NTP's background color while the NTP is visible, otherwise
// the web page's under-page background color, otherwise `kBackgroundColor`.
// It only observes the WebStates and pushes the color to its consumer while
// active.
@interface ContentBackgroundColorMediator : NSObject

// The consumer of the color. Assigning a different consumer while active
// immediately pushes the current color; reassigning the same consumer is a
// no-op.
@property(nonatomic, weak) id<ContentBackgroundColorConsumer> consumer;

// Whether the mediator observes the content and updates `consumer`. Defaults to
// `NO`. Becoming active pushes the current color; setting this after
// `-disconnect` is a no-op.
@property(nonatomic, assign, getter=isActive) BOOL active;

// The solid color that the NTP's background shows, or nil if unknown. Kept
// while inactive, since the NTP reports it whenever it changes.
@property(nonatomic, strong) UIColor* NTPBackgroundColor;

// Initializes the mediator with `webStateList`, which must be non-null and
// outlive this mediator (until `-disconnect` is called).
- (instancetype)initWithWebStateList:(WebStateList*)webStateList
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Stops observing and releases the WebStateList.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_CONTENT_BACKGROUND_COLOR_MEDIATOR_H_
