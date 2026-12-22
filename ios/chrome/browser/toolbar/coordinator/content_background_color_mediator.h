// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_CONTENT_BACKGROUND_COLOR_MEDIATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_CONTENT_BACKGROUND_COLOR_MEDIATOR_H_

#import <Foundation/Foundation.h>

@protocol ContentBackgroundColorConsumer;
class WebStateList;

// Works out the background color of the content shown for the active WebState
// of a Browser: the web page's under-page background color, or
// `kBackgroundColor` when there is no active WebState, when the NTP is visible
// (without reading the WebState's under-page background color), or when the
// page has no color. It only observes the WebStates and pushes the color to its
// consumer while active.
@interface ContentBackgroundColorMediator : NSObject

// The consumer of the color. Assigning a different consumer while active
// immediately pushes the current color; reassigning the same consumer is a
// no-op.
@property(nonatomic, weak) id<ContentBackgroundColorConsumer> consumer;

// Whether the mediator observes the content and updates `consumer`. Defaults to
// `NO`. Becoming active pushes the current color; setting this after
// `-disconnect` is a no-op.
@property(nonatomic, assign, getter=isActive) BOOL active;

// Initializes the mediator with `webStateList`, which must be non-null and
// outlive this mediator (until `-disconnect` is called).
- (instancetype)initWithWebStateList:(WebStateList*)webStateList
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Stops observing and releases the WebStateList.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_CONTENT_BACKGROUND_COLOR_MEDIATOR_H_
