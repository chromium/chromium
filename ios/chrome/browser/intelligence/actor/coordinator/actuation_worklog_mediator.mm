// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/coordinator/actuation_worklog_mediator.h"

#import "ios/chrome/browser/intelligence/actor/coordinator/actor_task_data_source.h"
#import "ios/chrome/browser/intelligence/actor/coordinator/actuation_suggestions_consumer.h"
#import "ios/chrome/browser/intelligence/actor/coordinator/actuation_worklog_entries_diff.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_intervention_consumer.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_consumer.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"

@interface ActuationWorklogMediator () <ActorTaskDataSourceObserver>
@end

@implementation ActuationWorklogMediator {
  // Whether a data source is observed. Tracked separately because
  // `_dataSource` is weak.
  BOOL _observing;
  // Source of the worklog of the observed task.
  __weak id<ActorTaskDataSource> _dataSource;
  // Handler of the user actions on the worklog of the observed task.
  __weak id<ActorTaskActionHandler> _actionHandler;
  // Latest applied state.
  ActuationWorklogState* _state;
}

#pragma mark - Public

- (void)startObservingDataSource:(id<ActorTaskDataSource>)dataSource
                   actionHandler:(id<ActorTaskActionHandler>)actionHandler {
  if (_observing && _dataSource == dataSource) {
    return;
  }
  [self stopObservingDataSource];

  _observing = YES;
  _actionHandler = actionHandler;
  _dataSource = dataSource;
  // Synchronously delivers the current state.
  [_dataSource addObserver:self];
}

- (void)stopObservingDataSource {
  if (!_observing) {
    return;
  }
  [_dataSource removeObserver:self];
  _dataSource = nil;
  _actionHandler = nil;
  _observing = NO;
  _state = nil;
  [self.consumer setActuationActive:NO];
  [self.consumer reset];
  [self.interventionConsumer setIntervention:nil];
  [self.suggestionsConsumer setSuggestions:nil
                   selectedSuggestionIndex:NSNotFound
                      forActiveWorklogItem:nil];
}

- (void)disconnect {
  [self stopObservingDataSource];
  self.consumer = nil;
  self.interventionConsumer = nil;
  self.suggestionsConsumer = nil;
}

#pragma mark - Private

// Sends `state` to consumers (which dedupe unchanged values). Diffs entries
// since the worklog consumer only appends or replaces the last entry,
// re-displaying from scratch when in-place updates aren't possible.
- (void)applyState:(ActuationWorklogState*)state {
  ActuationWorklogEntriesDiff diff =
      ComputeActuationWorklogEntriesDiff(_state.entries, state.entries);
  // Replayed entries are not animated, as the compact view would otherwise play
  // a transition for each past step.
  BOOL animated = _state != nil && !diff.reset;
  if (diff.reset) {
    [self.consumer reset];
  }
  _state = state;

  [self.consumer setActuationActive:state.actuationActive];
  [self.consumer setHeaderContentVariants:state.headerContent];
  [self updateEntriesWithDiff:diff
                    lastEntry:state.entries.lastObject
                     animated:animated];
  [self.interventionConsumer setIntervention:state.intervention];
  [self.suggestionsConsumer setSuggestions:state.suggestions
                   selectedSuggestionIndex:state.selectedSuggestionIndex
                      forActiveWorklogItem:state.suggestionsEntry.item];
}

// Applies `diff` to the consumer: replaces the last item if it changed, then
// appends the new ones. Only `lastEntry` gets its chip displayed.
- (void)updateEntriesWithDiff:(const ActuationWorklogEntriesDiff&)diff
                    lastEntry:(ActuationWorklogEntry*)lastEntry
                     animated:(BOOL)animated {
  if (ActuationWorklogEntry* entry = diff.replaced_last) {
    [self.consumer setLastItem:entry.item
                          chip:entry == lastEntry ? entry.chip : nil];
  }
  for (ActuationWorklogEntry* entry in diff.appended) {
    [self.consumer updateWorklogWithItem:entry.item
                                    chip:entry == lastEntry ? entry.chip : nil
                                animated:animated];
  }
}

#pragma mark - ActorTaskDataSourceObserver

- (void)taskDataSource:(id<ActorTaskDataSource>)dataSource
        didUpdateState:(ActuationWorklogState*)state {
  // Nothing is displayed until the task is registered.
  if (!state) {
    return;
  }
  [self applyState:state];
}

#pragma mark - ActuationWorklogMutator

- (void)stopActuation {
  [_actionHandler stopTask];
}

- (void)pauseActuation {
  [_actionHandler pauseTask];
}

#pragma mark - ActuationInterventionMutator

// Also declared by `ActuationWorklogMutator`, for the header.
- (void)didTriggerInterventionAction:(ActuationInterventionAction*)action {
  [_actionHandler resolveInterventionWithAction:action];
}

- (void)didSubmitText:(NSString*)text
      forIntervention:(ActuationInterventionData*)intervention {
  [_actionHandler resolveIntervention:intervention withReply:text];
}

#pragma mark - ActuationSuggestionsDelegate

- (void)suggestionsCoordinator:(ActuationSuggestionsCoordinator*)coordinator
    didSelectSuggestionAtIndex:(NSInteger)index {
  [_actionHandler selectSuggestionAtIndex:index];
}

@end
