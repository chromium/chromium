// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_HEADER_SOURCE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_HEADER_SOURCE_H_

#import <Foundation/Foundation.h>

@class GeminiHeaderConfigurations;
@protocol GeminiHeaderSource;

// Delegate notified when a `GeminiHeaderSource`'s header configurations change.
@protocol GeminiHeaderSourceDelegate <NSObject>

// Called when `headerSource.headerConfigurations` may have changed.
- (void)headerSourceDidUpdateConfigurations:
    (id<GeminiHeaderSource>)headerSource;

@end

// Provides the per-detent header configurations for one mode of the Gemini
// container, and handles taps on its header items.
@protocol GeminiHeaderSource <NSObject>

// Delegate notified when the source's configurations change. Setting this
// property does not trigger an initial callback; the owner must read
// `headerConfigurations` when activating a source.
@property(nonatomic, weak) id<GeminiHeaderSourceDelegate> delegate;

// Current non-nil bundle of header configurations for all container detents.
// Implementations must return a valid fallback bundle even before any backing
// data has arrived.
@property(nonatomic, readonly) GeminiHeaderConfigurations* headerConfigurations;

// Handles a tap on the header item identified by `identifier`. Only called on
// the source whose configurations are currently displayed, and only with an
// identifier produced by that source; an unknown identifier is a programmer
// error (implementations may assert with `NOTREACHED()`).
- (void)didTriggerItemWithIdentifier:(NSString*)identifier;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_HEADER_SOURCE_H_
