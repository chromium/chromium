// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_CONTAINER_CONSUMER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_CONTAINER_CONSUMER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"

enum class AssistantContainerDetent : NSInteger;
@class GeminiHeaderConfigurations;

// Consumer protocol for updating the Gemini Container UI state.
@protocol GeminiContainerConsumer <NSObject>

// Sets the Gemini view controller to be displayed inside the container.
- (void)setGeminiViewController:(UIViewController*)geminiViewController;

// Sets the per-detent configurations for the container header, or `nil` to
// hide and reset it.
- (void)setHeaderConfigurations:(GeminiHeaderConfigurations*)configurations;

// Sets the container's current sheet detent so the header can switch between
// the configurations provided by `-setHeaderConfigurations:`.
- (void)setDetent:(AssistantContainerDetent)detent;

// Updates the container's zero-state UI visibility.
- (void)updateZeroStateVisibility:(BOOL)visible;

// Sets how the actuation worklog is presented. At
// `ActuationWorklogDisplayModeExpanded`, the Gemini content, which shows the
// worklog inline, is shown between the worklog header and the intervention.
- (void)setWorklogDisplayMode:(ActuationWorklogDisplayMode)displayMode;

// Notifies consumer whether actuation is currently active.
- (void)setActuationActive:(BOOL)active;

// Sets whether the container content should have padding.
- (void)setHasPadding:(BOOL)hasPadding;

// Returns the fitting height of the container's current content.
- (CGFloat)contentHeight;

// Returns the container height that shows only the actuation header.
- (CGFloat)actuationMinimizedDetentHeight;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_CONTAINER_CONSUMER_H_
