// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_header_source.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/coordinator/actor_task_data_source.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_configuration.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_item.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Returns a header item with `identifier`.
IntelligenceHeaderItem* CreateHeaderItem(NSString* identifier) {
  return [IntelligenceHeaderItem itemWithIdentifier:identifier
                                               icon:[[UIImage alloc] init]
                                              title:@"Header item"
                            accessibilityIdentifier:identifier];
}

// Builds an `ActuationWorklogState` with distinct header content per display
// mode.
ActuationWorklogState* CreateState(bool actuation_active,
                                   IntelligenceHeaderItem* primary_item) {
  ActuationHeaderContent* minimized =
      [[ActuationHeaderContent alloc] initWithTitle:@"Minimized Title"
                                           subtitle:@"Minimized Subtitle"
                                        primaryItem:primary_item];
  ActuationHeaderContent* compact =
      [[ActuationHeaderContent alloc] initWithTitle:@"Compact Title"
                                           subtitle:nil
                                        primaryItem:primary_item];
  ActuationHeaderContent* expanded =
      [[ActuationHeaderContent alloc] initWithTitle:@"Expanded Title"
                                           subtitle:nil
                                        primaryItem:primary_item];
  ActuationHeaderContentVariants* variants =
      [[ActuationHeaderContentVariants alloc]
          initWithMinimizedContent:minimized
                    compactContent:compact
                   expandedContent:expanded];
  ActuationWorklogEntry* entry = [[ActuationWorklogEntry alloc]
      initWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Step 1"]
              chip:nil];
  return [[ActuationWorklogState alloc] initWithActuationActive:actuation_active
                                                       terminal:NO
                                                  headerContent:variants
                                                        entries:@[ entry ]
                                                   intervention:nil
                                                    suggestions:nil
                                        selectedSuggestionIndex:NSNotFound
                                               suggestionsEntry:nil];
}

// Verifies that `configuration` matches the idle fallback header with a close
// primary item.
void ExpectFallbackConfiguration(IntelligenceHeaderConfiguration* configuration,
                                 IntelligenceHeaderDensity expected_density) {
  ASSERT_NE(configuration, nil);
  EXPECT_EQ(configuration.density, expected_density);
  EXPECT_EQ(configuration.activity, IntelligenceHeaderActivity::kIdle);
  EXPECT_EQ(configuration.title, nil);
  EXPECT_EQ(configuration.subtitle, nil);
  EXPECT_NSEQ(configuration.primaryItem.identifier,
              kActuationHeaderCloseItemIdentifier);
}

}  // namespace

// Fake data source and action handler for `GeminiActuationHeaderSource` tests.
@interface FakeActuationHeaderTaskDataSource
    : NSObject <ActorTaskActionHandler, ActorTaskDataSource>
@property(nonatomic, strong) ActuationWorklogState* state;
@property(nonatomic, weak, readonly) id<ActorTaskDataSourceObserver> observer;
@property(nonatomic, assign, readonly) NSUInteger pauseTaskCallCount;
@property(nonatomic, assign, readonly) NSUInteger stopTaskCallCount;
// Number of `-resolveInterventionWithAction:` calls, including with `nil`.
@property(nonatomic, assign, readonly) NSUInteger resolveInterventionCallCount;
// Non-nil actions passed to `-resolveInterventionWithAction:`, in call order.
@property(nonatomic, readonly)
    NSMutableArray<ActuationInterventionAction*>* resolvedActions;
@end

@implementation FakeActuationHeaderTaskDataSource

- (instancetype)init {
  self = [super init];
  if (self) {
    _resolvedActions = [NSMutableArray array];
  }
  return self;
}

#pragma mark - Properties

- (void)setState:(ActuationWorklogState*)state {
  _state = state;
  [_observer taskDataSource:self didUpdateState:state];
}

#pragma mark - ActorTaskDataSource

- (void)addObserver:(id<ActorTaskDataSourceObserver>)observer {
  _observer = observer;
  [observer taskDataSource:self didUpdateState:self.state];
}

- (void)removeObserver:(id<ActorTaskDataSourceObserver>)observer {
  if (_observer == observer) {
    _observer = nil;
  }
}

#pragma mark - ActorTaskActionHandler

- (void)resolveInterventionWithAction:(ActuationInterventionAction*)action {
  ++_resolveInterventionCallCount;
  if (action) {
    [_resolvedActions addObject:action];
  }
}

- (void)resolveIntervention:(ActuationInterventionData*)intervention
                  withReply:(NSString*)reply {
  // No-op.
}

- (void)selectSuggestionAtIndex:(NSInteger)index {
  // No-op.
}

- (void)stopTask {
  _stopTaskCallCount++;
}

- (void)pauseTask {
  _pauseTaskCallCount++;
}

@end

// Records configuration update notifications from `GeminiHeaderSource`.
@interface FakeGeminiHeaderSourceDelegate
    : NSObject <GeminiHeaderSourceDelegate>
@property(nonatomic, assign, readonly) NSUInteger changeCount;
@property(nonatomic, strong, readonly)
    GeminiHeaderConfigurations* lastConfigurations;
@end

@implementation FakeGeminiHeaderSourceDelegate

#pragma mark - GeminiHeaderSourceDelegate

- (void)headerSourceDidUpdateConfigurations:
    (id<GeminiHeaderSource>)headerSource {
  _changeCount++;
  _lastConfigurations = headerSource.headerConfigurations;
}

@end

namespace {

class GeminiActuationHeaderSourceTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    source_ = [[GeminiActuationHeaderSource alloc] init];
    delegate_ = [[FakeGeminiHeaderSourceDelegate alloc] init];
    source_.delegate = delegate_;
  }

  GeminiActuationHeaderSource* source_;
  FakeGeminiHeaderSourceDelegate* delegate_;
};

// Tests that before any task state arrives, `headerConfigurations` exposes each
// detent's expected density, idle activity, and the fallback close item.
TEST_F(GeminiActuationHeaderSourceTest,
       TestFallbackConfigurationsAndDetentDensities) {
  GeminiHeaderConfigurations* configurations = source_.headerConfigurations;
  ASSERT_NE(configurations, nil);

  ExpectFallbackConfiguration(
      [configurations
          configurationForDetent:AssistantContainerDetent::kMinimized],
      IntelligenceHeaderDensity::kCondensed);
  ExpectFallbackConfiguration(
      [configurations configurationForDetent:AssistantContainerDetent::kMedium],
      IntelligenceHeaderDensity::kRegular);
  ExpectFallbackConfiguration(
      [configurations configurationForDetent:AssistantContainerDetent::kLarge],
      IntelligenceHeaderDensity::kRegular);
}

// Tests that observing a data source pushes per-detent configuration bundles on
// updates, replaces sources without a transient fallback, and pushes the
// fallback bundle on stop.
TEST_F(GeminiActuationHeaderSourceTest,
       TestObservingPushesPerDetentConfigurationsAndResetsOnStop) {
  FakeActuationHeaderTaskDataSource* data_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  IntelligenceHeaderItem* pause_item =
      CreateHeaderItem(kActuationHeaderPauseItemIdentifier);
  data_source.state = CreateState(/*actuation_active=*/true, pause_item);

  [source_ startObservingDataSource:data_source actionHandler:data_source];
  EXPECT_EQ(delegate_.changeCount, 1u);
  GeminiHeaderConfigurations* pushed = delegate_.lastConfigurations;
  ASSERT_NE(pushed, nil);

  IntelligenceHeaderConfiguration* minimized =
      [pushed configurationForDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(minimized.density, IntelligenceHeaderDensity::kCondensed);
  EXPECT_EQ(minimized.activity, IntelligenceHeaderActivity::kActive);
  EXPECT_NSEQ(minimized.title, @"Minimized Title");
  EXPECT_NSEQ(minimized.subtitle, @"Minimized Subtitle");
  EXPECT_EQ(minimized.primaryItem, pause_item);

  IntelligenceHeaderConfiguration* medium =
      [pushed configurationForDetent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(medium.density, IntelligenceHeaderDensity::kRegular);
  EXPECT_NSEQ(medium.title, @"Compact Title");
  EXPECT_EQ(medium.subtitle, nil);
  EXPECT_EQ(medium.primaryItem, pause_item);

  IntelligenceHeaderConfiguration* large =
      [pushed configurationForDetent:AssistantContainerDetent::kLarge];
  EXPECT_EQ(large.density, IntelligenceHeaderDensity::kRegular);
  EXPECT_NSEQ(large.title, @"Expanded Title");
  EXPECT_EQ(large.subtitle, nil);
  EXPECT_EQ(large.primaryItem, pause_item);

  // Subsequent state updates push a new bundle and allow a `nil` primary item
  // once content is present.
  data_source.state =
      CreateState(/*actuation_active=*/false, /*primary_item=*/nil);
  EXPECT_EQ(delegate_.changeCount, 2u);
  IntelligenceHeaderConfiguration* idle_medium = [delegate_.lastConfigurations
      configurationForDetent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(idle_medium.activity, IntelligenceHeaderActivity::kIdle);
  EXPECT_EQ(idle_medium.primaryItem, nil);

  // Replacing the observed data source detaches the previous source and pushes
  // a single update for the new state without a transient fallback.
  FakeActuationHeaderTaskDataSource* replacement_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  replacement_source.state = CreateState(/*actuation_active=*/true, pause_item);
  [source_ startObservingDataSource:replacement_source
                      actionHandler:replacement_source];
  EXPECT_EQ(data_source.observer, nil);
  EXPECT_EQ(static_cast<id>(replacement_source.observer), source_);
  EXPECT_EQ(delegate_.changeCount, 3u);
  EXPECT_EQ([delegate_.lastConfigurations
                configurationForDetent:AssistantContainerDetent::kMedium]
                .primaryItem,
            pause_item);

  // Stopping detaches from the data source and pushes the fallback bundle.
  [source_ stopObservingDataSource];
  EXPECT_EQ(replacement_source.observer, nil);
  EXPECT_EQ(delegate_.changeCount, 4u);
  ExpectFallbackConfiguration(
      [delegate_.lastConfigurations
          configurationForDetent:AssistantContainerDetent::kMedium],
      IntelligenceHeaderDensity::kRegular);
}

// Tests that updates from non-observed, detached, or `nil` data sources are
// ignored.
TEST_F(GeminiActuationHeaderSourceTest,
       TestIgnoresUpdatesFromNonObservedDataSource) {
  FakeActuationHeaderTaskDataSource* data_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  IntelligenceHeaderItem* pause_item =
      CreateHeaderItem(kActuationHeaderPauseItemIdentifier);
  data_source.state = CreateState(/*actuation_active=*/true, pause_item);

  [source_ startObservingDataSource:data_source actionHandler:data_source];
  ASSERT_EQ(delegate_.changeCount, 1u);
  id<ActorTaskDataSourceObserver> observer = data_source.observer;
  ASSERT_NE(observer, nil);

  FakeActuationHeaderTaskDataSource* other_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  [observer taskDataSource:other_source
            didUpdateState:CreateState(/*actuation_active=*/false,
                                       /*primary_item=*/nil)];
  EXPECT_EQ(delegate_.changeCount, 1u);
  IntelligenceHeaderConfiguration* active_medium = [source_.headerConfigurations
      configurationForDetent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(active_medium.activity, IntelligenceHeaderActivity::kActive);
  EXPECT_EQ(active_medium.primaryItem, pause_item);

  [source_ stopObservingDataSource];
  ASSERT_EQ(delegate_.changeCount, 2u);

  // Updates from the previously observed source or a `nil` source after stop
  // are ignored.
  [observer taskDataSource:data_source
            didUpdateState:CreateState(/*actuation_active=*/true, pause_item)];
  [observer taskDataSource:nil
            didUpdateState:CreateState(/*actuation_active=*/true, pause_item)];
  EXPECT_EQ(delegate_.changeCount, 2u);
  ExpectFallbackConfiguration(
      [source_.headerConfigurations
          configurationForDetent:AssistantContainerDetent::kMedium],
      IntelligenceHeaderDensity::kRegular);
}

// Tests that if the weak data source deallocates without stopping observation,
// `headerConfigurations` falls back to the idle default bundle and a later stop
// still clears observation state and notifies the delegate once.
TEST_F(GeminiActuationHeaderSourceTest,
       TestFallsBackToDefaultConfigurationWhenDataSourceDeallocates) {
  IntelligenceHeaderItem* pause_item =
      CreateHeaderItem(kActuationHeaderPauseItemIdentifier);

  __weak FakeActuationHeaderTaskDataSource* weak_data_source = nil;
  @autoreleasepool {
    FakeActuationHeaderTaskDataSource* data_source =
        [[FakeActuationHeaderTaskDataSource alloc] init];
    weak_data_source = data_source;
    data_source.state = CreateState(/*actuation_active=*/true, pause_item);
    [source_ startObservingDataSource:data_source actionHandler:data_source];
    ASSERT_EQ(delegate_.changeCount, 1u);
    EXPECT_NSEQ([delegate_.lastConfigurations
                    configurationForDetent:AssistantContainerDetent::kMedium]
                    .title,
                @"Compact Title");
  }
  ASSERT_EQ(weak_data_source, nil);

  id mock_container_handler =
      OCMStrictProtocolMock(@protocol(AssistantContainerCommands));
  source_.containerHandler = mock_container_handler;
  [source_ didTriggerItemWithIdentifier:kActuationHeaderViewItemIdentifier];
  EXPECT_OCMOCK_VERIFY(mock_container_handler);

  ExpectFallbackConfiguration(
      [source_.headerConfigurations
          configurationForDetent:AssistantContainerDetent::kMedium],
      IntelligenceHeaderDensity::kRegular);

  [source_ stopObservingDataSource];
  EXPECT_EQ(delegate_.changeCount, 2u);
  ExpectFallbackConfiguration(
      [delegate_.lastConfigurations
          configurationForDetent:AssistantContainerDetent::kMedium],
      IntelligenceHeaderDensity::kRegular);
  [source_ stopObservingDataSource];
  EXPECT_EQ(delegate_.changeCount, 2u);
}

// Tests that pause and close item triggers route to the observed action
// handler and are no-ops before observing or after stopping.
TEST_F(GeminiActuationHeaderSourceTest, TestItemTriggersRouteToActionHandler) {
  FakeActuationHeaderTaskDataSource* data_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];

  // Triggering items before observing any task is a safe no-op.
  [source_ didTriggerItemWithIdentifier:kActuationHeaderPauseItemIdentifier];
  [source_ didTriggerItemWithIdentifier:kActuationHeaderCloseItemIdentifier];

  [source_ startObservingDataSource:data_source actionHandler:data_source];

  [source_ didTriggerItemWithIdentifier:kActuationHeaderPauseItemIdentifier];
  EXPECT_EQ(data_source.pauseTaskCallCount, 1u);
  EXPECT_EQ(data_source.stopTaskCallCount, 0u);

  [source_ didTriggerItemWithIdentifier:kActuationHeaderCloseItemIdentifier];
  EXPECT_EQ(data_source.pauseTaskCallCount, 1u);
  EXPECT_EQ(data_source.stopTaskCallCount, 1u);

  // Triggering items after stopping does not call the detached action handler.
  [source_ stopObservingDataSource];
  [source_ didTriggerItemWithIdentifier:kActuationHeaderPauseItemIdentifier];
  [source_ didTriggerItemWithIdentifier:kActuationHeaderCloseItemIdentifier];
  EXPECT_EQ(data_source.pauseTaskCallCount, 1u);
  EXPECT_EQ(data_source.stopTaskCallCount, 1u);
}

// Tests that the intervention action item resolves the intervention action of
// the minimized header content and animates the container to medium, and is a
// no-op after stopping.
TEST_F(GeminiActuationHeaderSourceTest,
       TestInterventionActionItemResolvesMinimizedInterventionAction) {
  id mock_container_handler =
      OCMStrictProtocolMock(@protocol(AssistantContainerCommands));
  source_.containerHandler = mock_container_handler;
  FakeActuationHeaderTaskDataSource* data_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:@"action_title"];
  ActuationHeaderContent* minimized = [[ActuationHeaderContent alloc]
           initWithTitle:@"Minimized Title"
                subtitle:nil
             primaryItem:nil
          secondaryItems:@[ CreateHeaderItem(
                             kActuationHeaderInterventionActionItemIdentifier) ]
      interventionAction:action];
  ActuationHeaderContent* other =
      [[ActuationHeaderContent alloc] initWithTitle:@"Task Title"
                                           subtitle:nil
                                        primaryItem:nil];
  data_source.state = [[ActuationWorklogState alloc]
      initWithActuationActive:YES
                     terminal:NO
                headerContent:[[ActuationHeaderContentVariants alloc]
                                  initWithMinimizedContent:minimized
                                            compactContent:other
                                           expandedContent:other]
                      entries:@[]
                 intervention:nil
                  suggestions:nil
      selectedSuggestionIndex:NSNotFound
             suggestionsEntry:nil];
  [source_ startObservingDataSource:data_source actionHandler:data_source];

  OCMExpect([mock_container_handler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  [source_ didTriggerItemWithIdentifier:
               kActuationHeaderInterventionActionItemIdentifier];
  EXPECT_OCMOCK_VERIFY(mock_container_handler);
  ASSERT_EQ(data_source.resolveInterventionCallCount, 1u);
  ASSERT_EQ(data_source.resolvedActions.count, 1u);
  EXPECT_EQ(data_source.resolvedActions.firstObject, action);
  EXPECT_EQ(data_source.stopTaskCallCount, 0u);

  // The strict mock fails on any further container animation.
  [source_ stopObservingDataSource];
  [source_ didTriggerItemWithIdentifier:
               kActuationHeaderInterventionActionItemIdentifier];
  EXPECT_EQ(data_source.resolveInterventionCallCount, 1u);
  EXPECT_OCMOCK_VERIFY(mock_container_handler);
}

// Tests that re-observing the same data source updates the action handler
// without pushing a duplicate delegate notification.
TEST_F(GeminiActuationHeaderSourceTest,
       TestReobservingSameDataSourceUpdatesActionHandlerWithoutNotify) {
  FakeActuationHeaderTaskDataSource* data_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  FakeActuationHeaderTaskDataSource* updated_action_handler =
      [[FakeActuationHeaderTaskDataSource alloc] init];

  [source_ startObservingDataSource:data_source actionHandler:data_source];
  ASSERT_EQ(delegate_.changeCount, 1u);

  [source_ startObservingDataSource:data_source
                      actionHandler:updated_action_handler];
  EXPECT_EQ(delegate_.changeCount, 1u);

  [source_ didTriggerItemWithIdentifier:kActuationHeaderPauseItemIdentifier];
  EXPECT_EQ(data_source.pauseTaskCallCount, 0u);
  EXPECT_EQ(updated_action_handler.pauseTaskCallCount, 1u);
}

// Tests that observing a data source with `nil` state (and replacing an active
// task with one) pushes the fallback bundle, and attaching a delegate
// afterwards does not fire an initial callback.
TEST_F(GeminiActuationHeaderSourceTest,
       TestNilStateDataSourceAndLateDelegateAttachment) {
  source_.delegate = nil;

  FakeActuationHeaderTaskDataSource* active_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  IntelligenceHeaderItem* pause_item =
      CreateHeaderItem(kActuationHeaderPauseItemIdentifier);
  active_source.state = CreateState(/*actuation_active=*/true, pause_item);
  [source_ startObservingDataSource:active_source actionHandler:active_source];

  // Setting `delegate` after state is already available must not fire an
  // initial callback.
  source_.delegate = delegate_;
  EXPECT_EQ(delegate_.changeCount, 0u);

  // Replacing with an unregistered (`nil`-state) data source notifies once and
  // pushes the fallback idle close bundle.
  FakeActuationHeaderTaskDataSource* unregistered_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  [source_ startObservingDataSource:unregistered_source
                      actionHandler:unregistered_source];
  EXPECT_EQ(delegate_.changeCount, 1u);
  ExpectFallbackConfiguration(
      [delegate_.lastConfigurations
          configurationForDetent:AssistantContainerDetent::kMedium],
      IntelligenceHeaderDensity::kRegular);
}

// Tests that `secondaryItems` are forwarded per detent and triggering the view
// intervention item animates the container to medium while observing, and is a
// no-op before observing or after stopping.
TEST_F(GeminiActuationHeaderSourceTest,
       TestSecondaryItemsAndViewItemTriggerExpandsToMedium) {
  id mock_container_handler =
      OCMStrictProtocolMock(@protocol(AssistantContainerCommands));
  source_.containerHandler = mock_container_handler;

  // Before observing, triggering the view item is a no-op.
  [source_ didTriggerItemWithIdentifier:kActuationHeaderViewItemIdentifier];
  EXPECT_OCMOCK_VERIFY(mock_container_handler);

  IntelligenceHeaderItem* view_item = [IntelligenceHeaderItem
      callToActionWithIdentifier:kActuationHeaderViewItemIdentifier
                           title:@"View"
         accessibilityIdentifier:
             kActuationHeaderViewButtonAccessibilityIdentifier];
  ActuationHeaderContent* minimized =
      [[ActuationHeaderContent alloc] initWithTitle:@"Minimized Title"
                                           subtitle:nil
                                        primaryItem:nil
                                     secondaryItems:@[ view_item ]];
  ActuationHeaderContent* regular =
      [[ActuationHeaderContent alloc] initWithTitle:@"Task Title"
                                           subtitle:nil
                                        primaryItem:nil];
  ActuationHeaderContentVariants* variants =
      [[ActuationHeaderContentVariants alloc] initWithMinimizedContent:minimized
                                                        compactContent:regular
                                                       expandedContent:regular];
  FakeActuationHeaderTaskDataSource* data_source =
      [[FakeActuationHeaderTaskDataSource alloc] init];
  data_source.state =
      [[ActuationWorklogState alloc] initWithActuationActive:YES
                                                    terminal:NO
                                               headerContent:variants
                                                     entries:@[]
                                                intervention:nil
                                                 suggestions:nil
                                     selectedSuggestionIndex:NSNotFound
                                            suggestionsEntry:nil];
  [source_ startObservingDataSource:data_source actionHandler:data_source];

  GeminiHeaderConfigurations* pushed = delegate_.lastConfigurations;
  EXPECT_NSEQ(
      [pushed configurationForDetent:AssistantContainerDetent::kMinimized]
          .secondaryItems,
      @[ view_item ]);
  EXPECT_EQ([pushed configurationForDetent:AssistantContainerDetent::kMedium]
                .secondaryItems.count,
            0u);

  OCMExpect([mock_container_handler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  [source_ didTriggerItemWithIdentifier:kActuationHeaderViewItemIdentifier];
  EXPECT_OCMOCK_VERIFY(mock_container_handler);
  EXPECT_EQ(data_source.pauseTaskCallCount, 0u);
  EXPECT_EQ(data_source.stopTaskCallCount, 0u);

  // After stopping, triggering the view item is a no-op again.
  [source_ stopObservingDataSource];
  [source_ didTriggerItemWithIdentifier:kActuationHeaderViewItemIdentifier];
  EXPECT_OCMOCK_VERIFY(mock_container_handler);
}

}  // namespace
