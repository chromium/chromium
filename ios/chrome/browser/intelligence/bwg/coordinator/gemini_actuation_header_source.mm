// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_header_source.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/coordinator/actor_task_data_source.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_worklog_display_mode.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_configuration.h"

namespace {

// Returns the header density for `detent`. The minimized detent uses condensed
// padding so title and subtitle fit in roughly the height of a single-line
// regular header.
IntelligenceHeaderDensity HeaderDensityForDetent(
    AssistantContainerDetent detent) {
  switch (detent) {
    case AssistantContainerDetent::kMinimized:
      return IntelligenceHeaderDensity::kCondensed;
    case AssistantContainerDetent::kMedium:
    case AssistantContainerDetent::kLarge:
      return IntelligenceHeaderDensity::kRegular;
  }
  NOTREACHED();
}

// Builds the header configuration for `detent` from `state` (falling back to an
// idle header with a close item when `state` has no content).
IntelligenceHeaderConfiguration* ConfigurationForDetent(
    AssistantContainerDetent detent,
    ActuationWorklogState* state) {
  ActuationHeaderContent* content = [state.headerContent
      contentForDisplayMode:ActuationWorklogDisplayModeForDetent(detent)];
  IntelligenceHeaderActivity activity =
      state.actuationActive ? IntelligenceHeaderActivity::kActive
                            : IntelligenceHeaderActivity::kIdle;
  return [[IntelligenceHeaderConfiguration alloc]
      initWithLeadingIcon:nil
                    title:content.title
                 subtitle:content.subtitle
                 activity:activity
                  density:HeaderDensityForDetent(detent)
              primaryItem:content ? content.primaryItem
                                  : ActuationHeaderCloseItem()
           secondaryItems:content.secondaryItems];
}

}  // namespace

@interface GeminiActuationHeaderSource () <ActorTaskDataSourceObserver>
@end

@implementation GeminiActuationHeaderSource {
  // Whether a data source is currently observed. Tracked separately because
  // `_dataSource` is weak.
  BOOL _observing;
  // Observed data source for the active actuation task.
  __weak id<ActorTaskDataSource> _dataSource;
  // Handler for user actions triggered from the header.
  __weak id<ActorTaskActionHandler> _actionHandler;
}

// Declared in `GeminiHeaderSource` protocol, so not autosynthesized.
@synthesize delegate = _delegate;

#pragma mark - Public

- (void)startObservingDataSource:(id<ActorTaskDataSource>)dataSource
                   actionHandler:(id<ActorTaskActionHandler>)actionHandler {
  CHECK(dataSource);
  if (_observing && _dataSource == dataSource) {
    _actionHandler = actionHandler;
    return;
  }
  // Detach without notifying `delegate` so replacing an active task does not
  // flash the fallback header before `addObserver:` delivers the new state.
  [self detachFromDataSource];
  _observing = YES;
  _dataSource = dataSource;
  _actionHandler = actionHandler;
  // Synchronously delivers the current state.
  [_dataSource addObserver:self];
}

- (void)stopObservingDataSource {
  if (!_observing) {
    return;
  }
  [self detachFromDataSource];
  [self.delegate headerSourceDidUpdateConfigurations:self];
}

#pragma mark - GeminiHeaderSource

- (GeminiHeaderConfigurations*)headerConfigurations {
  ActuationWorklogState* state = _dataSource.state;
  return [[GeminiHeaderConfigurations alloc]
      initWithMinimizedConfiguration:ConfigurationForDetent(
                                         AssistantContainerDetent::kMinimized,
                                         state)
                 mediumConfiguration:ConfigurationForDetent(
                                         AssistantContainerDetent::kMedium,
                                         state)
                  largeConfiguration:ConfigurationForDetent(
                                         AssistantContainerDetent::kLarge,
                                         state)];
}

- (void)didTriggerItemWithIdentifier:(NSString*)identifier {
  if ([identifier isEqualToString:kActuationHeaderPauseItemIdentifier]) {
    [_actionHandler pauseTask];
    return;
  }
  if ([identifier isEqualToString:kActuationHeaderCloseItemIdentifier]) {
    [_actionHandler stopTask];
    return;
  }
  if ([identifier isEqualToString:kActuationHeaderViewItemIdentifier]) {
    // Only expand while a live task data source is observed, since
    // `containerHandler` outlives individual tasks.
    if (_dataSource) {
      // The medium detent fits the compact worklog and the intervention.
      [self.containerHandler
          animateAssistantContainerToDetent:AssistantContainerDetent::kMedium];
    }
    return;
  }
  if ([identifier
          isEqualToString:kActuationHeaderInterventionActionItemIdentifier]) {
    // Only the minimized header offers the item. The action handler ignores
    // actions of an intervention that is no longer pending.
    ActuationHeaderContent* content = [_dataSource.state.headerContent
        contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
    [_actionHandler resolveInterventionWithAction:content.interventionAction];
    // Returns to the medium detent to show the task continuing. Expands after
    // resolving so the worklog no longer shows the resolved intervention.
    if (_dataSource) {
      [self.containerHandler
          animateAssistantContainerToDetent:AssistantContainerDetent::kMedium];
    }
    return;
  }
  NOTREACHED();
}

#pragma mark - ActorTaskDataSourceObserver

- (void)taskDataSource:(id<ActorTaskDataSource>)dataSource
        didUpdateState:(ActuationWorklogState*)state {
  // Ignore updates from unobserved, detached, or `nil` data sources.
  if (!dataSource || dataSource != _dataSource) {
    return;
  }
  [self.delegate headerSourceDidUpdateConfigurations:self];
}

#pragma mark - Private

// Removes observation from `_dataSource` and clears task references.
- (void)detachFromDataSource {
  if (!_observing) {
    return;
  }
  [_dataSource removeObserver:self];
  _dataSource = nil;
  _actionHandler = nil;
  _observing = NO;
}

@end
