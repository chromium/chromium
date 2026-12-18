// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_header_manager.h"

#import <optional>

#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_ui_state_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_header_source.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_consumer.h"

@interface GeminiContainerHeaderManager () <GeminiHeaderSourceDelegate>
@end

@implementation GeminiContainerHeaderManager {
  // Header source displayed while an actuation task is active.
  id<GeminiHeaderSource> _actuationHeaderSource;
  // Latest applied container UI state, or `std::nullopt` before the first UI
  // state is received.
  std::optional<GeminiContainerUIState> _currentUIState;
  // Cached snapshot from the active header source so detent-only updates reuse
  // the same instance instead of re-reading from the source and triggering
  // redundant configuration-change work in the consumer. Cleared when the
  // active source changes, reports an update, or disconnects.
  GeminiHeaderConfigurations* _currentConfigurations;
}

- (instancetype)initWithActuationHeaderSource:
    (id<GeminiHeaderSource>)actuationHeaderSource {
  self = [super init];
  if (self) {
    _actuationHeaderSource = actuationHeaderSource;
  }
  return self;
}

#pragma mark - Properties

- (void)setConsumer:(id<GeminiContainerConsumer>)consumer {
  if (_consumer == consumer) {
    return;
  }
  _consumer = consumer;
  [self pushToConsumer];
}

#pragma mark - Public

- (void)updateForUIState:(const GeminiContainerUIState&)UIState {
  id<GeminiHeaderSource> previousSource = [self activeHeaderSource];
  BOOL detentChanged =
      !_currentUIState || _currentUIState->detent != UIState.detent;
  _currentUIState = UIState;
  id<GeminiHeaderSource> newSource = [self activeHeaderSource];
  BOOL sourceChanged = (newSource != previousSource);

  if (sourceChanged) {
    previousSource.delegate = nil;
    newSource.delegate = self;
    _currentConfigurations = nil;
  }

  if (sourceChanged || detentChanged) {
    [self pushToConsumer];
  }
}

- (void)didTriggerHeaderItemWithIdentifier:(NSString*)identifier {
  // Only forward taps while a configuration is pushed to a consumer, since
  // sources only expect identifiers from the currently displayed header.
  if (!self.consumer || !_currentUIState) {
    return;
  }
  [[self activeHeaderSource] didTriggerItemWithIdentifier:identifier];
}

- (void)disconnect {
  [self activeHeaderSource].delegate = nil;
  _actuationHeaderSource = nil;
  _currentConfigurations = nil;
  self.consumer = nil;
  _currentUIState.reset();
}

#pragma mark - GeminiHeaderSourceDelegate

- (void)headerSourceDidUpdateConfigurations:
    (id<GeminiHeaderSource>)headerSource {
  // Ignore updates from inactive, detached, or `nil` sources.
  if (!headerSource || headerSource != [self activeHeaderSource]) {
    return;
  }
  _currentConfigurations = nil;
  [self pushToConsumer];
}

#pragma mark - Private

// Returns the header source for `_currentUIState`, or `nil` when no native
// header is shown.
- (id<GeminiHeaderSource>)activeHeaderSource {
  return (_currentUIState && _currentUIState->actuating)
             ? _actuationHeaderSource
             : nil;
}

// Pushes the active header configurations and current detent to `self.consumer`
// in a single update.
- (void)pushToConsumer {
  id<GeminiContainerConsumer> consumer = self.consumer;
  // Wait until both a consumer and an initial UI state are available.
  if (!consumer || !_currentUIState) {
    return;
  }
  id<GeminiHeaderSource> activeSource = [self activeHeaderSource];
  if (activeSource && !_currentConfigurations) {
    _currentConfigurations = activeSource.headerConfigurations;
  }
  [consumer setHeaderConfigurations:_currentConfigurations
                             detent:_currentUIState->detent];
}

@end
