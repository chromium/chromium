// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_HEADER_MANAGER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_HEADER_MANAGER_H_

#import <Foundation/Foundation.h>

@protocol GeminiContainerConsumer;
struct GeminiContainerUIState;
@protocol GeminiHeaderSource;

// Manages the container header for the Gemini bottom sheet. Selects the active
// `GeminiHeaderSource` for the current `GeminiContainerUIState`, pushes header
// configurations and detent changes to `consumer`, and routes header item taps
// back to the active source.
@interface GeminiContainerHeaderManager : NSObject

// Consumer displaying the container header. Setting a new non-nil consumer
// replays the latest detent and active header configurations if a UI state has
// already been received.
@property(nonatomic, weak) id<GeminiContainerConsumer> consumer;

// Initializes the manager with the optional header source used while actuating.
- (instancetype)initWithActuationHeaderSource:
    (id<GeminiHeaderSource>)actuationHeaderSource NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Updates the active header source and detent for `UIState`, pushing changes to
// `consumer`. Because `GeminiContainerUIStateManager`'s `-updateDetent:` does
// not notify `didChangeUIState:`, callers must also invoke this on user-driven
// detent changes (e.g., from `assistantContainer:didChangeDetent:`).
- (void)updateForUIState:(const GeminiContainerUIState&)UIState;

// Forwards a tap on the header accessory item identified by `identifier` to the
// currently active header source when `consumer` is attached and a UI state has
// been received.
- (void)didTriggerHeaderItemWithIdentifier:(NSString*)identifier;

// Detaches the active header source and clears references before deallocation.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_HEADER_MANAGER_H_
