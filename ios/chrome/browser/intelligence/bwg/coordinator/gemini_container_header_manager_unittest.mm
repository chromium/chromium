// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_header_manager.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_ui_state_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_header_source.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_consumer.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_configuration.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Builds a `GeminiHeaderConfigurations` bundle with `title` across detents.
GeminiHeaderConfigurations* CreateConfigurations(NSString* title) {
  IntelligenceHeaderConfiguration* minimized =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:title
                     subtitle:@"Subtitle"
                     activity:IntelligenceHeaderActivity::kIdle
                      density:IntelligenceHeaderDensity::kCondensed
                  primaryItem:nil
               secondaryItems:nil];
  IntelligenceHeaderConfiguration* regular =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:title
                     subtitle:nil
                     activity:IntelligenceHeaderActivity::kIdle
                      density:IntelligenceHeaderDensity::kRegular
                  primaryItem:nil
               secondaryItems:nil];
  return [[GeminiHeaderConfigurations alloc]
      initWithMinimizedConfiguration:minimized
                 mediumConfiguration:regular
                  largeConfiguration:regular];
}

}  // namespace

// Fake `GeminiHeaderSource` for `GeminiContainerHeaderManager` tests.
@interface FakeContainerHeaderSource : NSObject <GeminiHeaderSource>
@property(nonatomic, strong) GeminiHeaderConfigurations* headerConfigurations;
@property(nonatomic, assign, readonly) NSUInteger delegateAssignmentCount;
@property(nonatomic, assign, readonly) NSUInteger configurationsReadCount;
@property(nonatomic, copy, readonly) NSArray<NSString*>* triggeredIdentifiers;
- (instancetype)initWithConfigurations:
    (GeminiHeaderConfigurations*)configurations;
- (void)notifyDelegate;
@end

@implementation FakeContainerHeaderSource {
  NSMutableArray<NSString*>* _triggeredIdentifiers;
}

// Synthesize protocol property from `GeminiHeaderSource` so Clang generates
// the getter and `_delegate` backing ivar alongside the custom setter.
@synthesize delegate = _delegate;

- (instancetype)initWithConfigurations:
    (GeminiHeaderConfigurations*)configurations {
  self = [super init];
  if (self) {
    _headerConfigurations = configurations;
    _triggeredIdentifiers = [NSMutableArray array];
  }
  return self;
}

- (NSArray<NSString*>*)triggeredIdentifiers {
  return [_triggeredIdentifiers copy];
}

- (void)notifyDelegate {
  [self.delegate headerSourceDidUpdateConfigurations:self];
}

#pragma mark - GeminiHeaderSource

- (GeminiHeaderConfigurations*)headerConfigurations {
  _configurationsReadCount++;
  return _headerConfigurations;
}

- (void)setDelegate:(id<GeminiHeaderSourceDelegate>)delegate {
  _delegate = delegate;
  _delegateAssignmentCount++;
}

- (void)didTriggerItemWithIdentifier:(NSString*)identifier {
  [_triggeredIdentifiers addObject:identifier];
}

@end

// Fake `GeminiContainerConsumer` recording header and detent updates.
@interface FakeContainerHeaderConsumer : NSObject <GeminiContainerConsumer>
@property(nonatomic, strong, readonly)
    GeminiHeaderConfigurations* headerConfigurations;
@property(nonatomic, assign, readonly) AssistantContainerDetent detent;
@property(nonatomic, assign, readonly) NSUInteger updateCallCount;
@end

@implementation FakeContainerHeaderConsumer

- (instancetype)init {
  self = [super init];
  if (self) {
    _detent = AssistantContainerDetent::kMedium;
  }
  return self;
}

#pragma mark - GeminiContainerConsumer

- (void)setGeminiViewController:(UIViewController*)geminiViewController {
  // No-op.
}

- (void)setHeaderConfigurations:(GeminiHeaderConfigurations*)configurations
                         detent:(AssistantContainerDetent)detent {
  _headerConfigurations = configurations;
  _detent = detent;
  _updateCallCount++;
}

- (void)updateZeroStateVisibility:(BOOL)visible {
  // No-op.
}

- (void)setWorklogDisplayMode:(ActuationWorklogDisplayMode)displayMode {
  // No-op.
}

- (void)setActuationActive:(BOOL)active {
  // No-op.
}

- (void)setHasPadding:(BOOL)hasPadding {
  // No-op.
}

- (CGFloat)contentHeight {
  return 0.0;
}

- (CGFloat)actuationMinimizedDetentHeight {
  return 0.0;
}

@end

class GeminiContainerHeaderManagerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    initial_configurations_ = CreateConfigurations(@"Actuation");
    actuation_source_ = [[FakeContainerHeaderSource alloc]
        initWithConfigurations:initial_configurations_];
    consumer_ = [[FakeContainerHeaderConsumer alloc] init];
    manager_ = [[GeminiContainerHeaderManager alloc]
        initWithActuationHeaderSource:actuation_source_];
    manager_.consumer = consumer_;
  }

  void TearDown() override {
    [manager_ disconnect];
    PlatformTest::TearDown();
  }

  GeminiHeaderConfigurations* initial_configurations_;
  FakeContainerHeaderSource* actuation_source_;
  FakeContainerHeaderConsumer* consumer_;
  GeminiContainerHeaderManager* manager_;
};

// Tests that non-actuating UI states forward detent changes with `nil` header
// configurations without activating the actuation header source.
TEST_F(GeminiContainerHeaderManagerTest,
       NonActuatingStateUpdatesDetentWithoutHeader) {
  [manager_ updateForUIState:GeminiContainerUIState::ZeroState(
                                 AssistantContainerDetent::kMedium)];
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(consumer_.headerConfigurations, nil);
  EXPECT_EQ(consumer_.updateCallCount, 1u);
  EXPECT_EQ(actuation_source_.delegate, nil);

  [manager_ updateForUIState:GeminiContainerUIState::Minimized(
                                 /*has_grabber=*/YES)];
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMinimized);
  EXPECT_EQ(consumer_.headerConfigurations, nil);
  EXPECT_EQ(consumer_.updateCallCount, 2u);
  EXPECT_EQ(actuation_source_.delegate, nil);
}

// Tests that entering actuation attaches the manager as delegate and pushes the
// actuation header configurations together with the target detent in one call.
TEST_F(GeminiContainerHeaderManagerTest,
       ActuatingStateActivatesSourceAndPushesConfigurations) {
  [manager_ updateForUIState:GeminiContainerUIState::ZeroState(
                                 AssistantContainerDetent::kLarge)];
  const NSUInteger calls_before = consumer_.updateCallCount;

  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];

  EXPECT_EQ(actuation_source_.delegate,
            static_cast<id<GeminiHeaderSourceDelegate>>(manager_));
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(consumer_.headerConfigurations, initial_configurations_);
  EXPECT_EQ(consumer_.updateCallCount, calls_before + 1u);
}

// Tests that changing detents while staying in actuation updates the detent
// while reusing the cached configurations without re-attaching or re-reading
// the source.
TEST_F(GeminiContainerHeaderManagerTest,
       DetentChangeWhileActuatingReusesConfigurations) {
  GeminiContainerUIState state = GeminiContainerUIState::Actuating();
  [manager_ updateForUIState:state];
  const NSUInteger initial_delegate_assignments =
      actuation_source_.delegateAssignmentCount;
  const NSUInteger initial_config_reads =
      actuation_source_.configurationsReadCount;
  const NSUInteger initial_update_calls = consumer_.updateCallCount;

  state.detent = AssistantContainerDetent::kMinimized;
  [manager_ updateForUIState:state];
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMinimized);
  EXPECT_EQ(consumer_.headerConfigurations, initial_configurations_);

  state.detent = AssistantContainerDetent::kLarge;
  [manager_ updateForUIState:state];
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kLarge);
  EXPECT_EQ(consumer_.headerConfigurations, initial_configurations_);

  EXPECT_EQ(actuation_source_.delegateAssignmentCount,
            initial_delegate_assignments);
  EXPECT_EQ(actuation_source_.configurationsReadCount, initial_config_reads);
  EXPECT_EQ(consumer_.updateCallCount, initial_update_calls + 2u);
}

// Tests that configuration updates from the active header source are forwarded
// to the consumer.
TEST_F(GeminiContainerHeaderManagerTest,
       SourceUpdatePushesNewConfigurationsToConsumer) {
  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];

  GeminiHeaderConfigurations* updated_configurations =
      CreateConfigurations(@"Updated task");
  actuation_source_.headerConfigurations = updated_configurations;
  [actuation_source_ notifyDelegate];

  EXPECT_EQ(consumer_.headerConfigurations, updated_configurations);
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMedium);
}

// Tests that leaving actuation clears the header together with the new detent
// in one call, detaches the source delegate, and ignores subsequent
// notifications from it.
TEST_F(GeminiContainerHeaderManagerTest,
       ExitingActuationDetachesSourceAndClearsHeader) {
  GeminiContainerUIState actuating_large = GeminiContainerUIState::Actuating();
  actuating_large.detent = AssistantContainerDetent::kLarge;
  [manager_ updateForUIState:actuating_large];
  const NSUInteger calls_before_exit = consumer_.updateCallCount;

  [manager_ updateForUIState:GeminiContainerUIState::ExpandedResponse()];

  EXPECT_EQ(actuation_source_.delegate, nil);
  EXPECT_EQ(consumer_.headerConfigurations, nil);
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(consumer_.updateCallCount, calls_before_exit + 1u);

  // Even a direct stale or `nil` callback is ignored once detached.
  const NSUInteger calls_after_exit = consumer_.updateCallCount;
  actuation_source_.headerConfigurations = CreateConfigurations(@"Stale");
  [static_cast<id<GeminiHeaderSourceDelegate>>(manager_)
      headerSourceDidUpdateConfigurations:actuation_source_];
  [static_cast<id<GeminiHeaderSourceDelegate>>(manager_)
      headerSourceDidUpdateConfigurations:nil];
  EXPECT_EQ(consumer_.headerConfigurations, nil);
  EXPECT_EQ(consumer_.updateCallCount, calls_after_exit);
}

// Tests that entering and exiting actuation at the same detent each push a
// single update, and that redundant state updates with unchanged detent and
// source are no-ops.
TEST_F(GeminiContainerHeaderManagerTest,
       SameDetentTransitionsAndIdempotentUpdates) {
  [manager_ updateForUIState:GeminiContainerUIState::ZeroState(
                                 AssistantContainerDetent::kMedium)];
  EXPECT_EQ(consumer_.updateCallCount, 1u);
  EXPECT_EQ(consumer_.headerConfigurations, nil);

  // Non-header state change at the same detent does nothing.
  [manager_ updateForUIState:GeminiContainerUIState::ExpandedResponse()];
  EXPECT_EQ(consumer_.updateCallCount, 1u);

  // Enter actuation at the same detent (`kMedium`).
  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];
  EXPECT_EQ(consumer_.updateCallCount, 2u);
  EXPECT_EQ(consumer_.headerConfigurations, initial_configurations_);
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMedium);

  // Identical actuating state update is a no-op.
  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];
  EXPECT_EQ(consumer_.updateCallCount, 2u);

  // Exit actuation at the same detent (`kMedium`).
  [manager_ updateForUIState:GeminiContainerUIState::ExpandedResponse()];
  EXPECT_EQ(consumer_.updateCallCount, 3u);
  EXPECT_EQ(consumer_.headerConfigurations, nil);
  EXPECT_EQ(consumer_.detent, AssistantContainerDetent::kMedium);
}

// Tests that header source updates do not read `headerConfigurations` while no
// consumer is attached, and that switching consumers syncs the new consumer
// cleanly for both actuating and non-actuating states.
TEST_F(GeminiContainerHeaderManagerTest,
       SourceUpdatesWithoutConsumerAndConsumerReplacement) {
  GeminiContainerHeaderManager* manager = [[GeminiContainerHeaderManager alloc]
      initWithActuationHeaderSource:actuation_source_];
  [manager updateForUIState:GeminiContainerUIState::Actuating()];
  const NSUInteger reads_before_notify =
      actuation_source_.configurationsReadCount;

  [actuation_source_ notifyDelegate];
  EXPECT_EQ(actuation_source_.configurationsReadCount, reads_before_notify);

  // Switching to a replacement consumer replays the active header and stops
  // updating the old consumer.
  FakeContainerHeaderConsumer* consumer_a =
      [[FakeContainerHeaderConsumer alloc] init];
  FakeContainerHeaderConsumer* consumer_b =
      [[FakeContainerHeaderConsumer alloc] init];
  manager.consumer = consumer_a;
  manager.consumer = consumer_b;
  EXPECT_EQ(consumer_b.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(consumer_b.headerConfigurations, initial_configurations_);

  GeminiHeaderConfigurations* updated = CreateConfigurations(@"Second");
  actuation_source_.headerConfigurations = updated;
  [actuation_source_ notifyDelegate];
  EXPECT_EQ(consumer_a.headerConfigurations, initial_configurations_);
  EXPECT_EQ(consumer_b.headerConfigurations, updated);

  // Late consumer attachment while non-actuating pushes `nil` configurations
  // with the current detent in one call.
  [manager updateForUIState:GeminiContainerUIState::Minimized(
                                /*has_grabber=*/YES)];
  FakeContainerHeaderConsumer* consumer_c =
      [[FakeContainerHeaderConsumer alloc] init];
  manager.consumer = consumer_c;
  EXPECT_EQ(consumer_c.headerConfigurations, nil);
  EXPECT_EQ(consumer_c.detent, AssistantContainerDetent::kMinimized);
  EXPECT_EQ(consumer_c.updateCallCount, 1u);

  [manager disconnect];
}

// Tests that header item taps are forwarded only while a consumer is attached
// and a source is active.
TEST_F(GeminiContainerHeaderManagerTest,
       ForwardsHeaderItemTapsToActiveSourceOnly) {
  [manager_ didTriggerHeaderItemWithIdentifier:@"before_actuation"];
  EXPECT_EQ(actuation_source_.triggeredIdentifiers.count, 0u);

  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];
  [manager_ didTriggerHeaderItemWithIdentifier:@"pause_item"];
  NSArray<NSString*>* expected = @[ @"pause_item" ];
  EXPECT_NSEQ(actuation_source_.triggeredIdentifiers, expected);

  manager_.consumer = nil;
  [manager_ didTriggerHeaderItemWithIdentifier:@"without_consumer"];
  EXPECT_NSEQ(actuation_source_.triggeredIdentifiers, expected);
  manager_.consumer = consumer_;

  [manager_ updateForUIState:GeminiContainerUIState::ExpandedResponse()];
  [manager_ didTriggerHeaderItemWithIdentifier:@"after_actuation"];
  EXPECT_NSEQ(actuation_source_.triggeredIdentifiers, expected);
}

// Tests that attaching a consumer after a UI state is already set immediately
// replays the detent and active header configurations in one call, and
// re-assigning the same consumer is a no-op.
TEST_F(GeminiContainerHeaderManagerTest,
       ConsumerAttachedAfterUIStateSyncsCurrentDetentAndHeader) {
  GeminiContainerHeaderManager* late_manager =
      [[GeminiContainerHeaderManager alloc]
          initWithActuationHeaderSource:actuation_source_];
  [late_manager updateForUIState:GeminiContainerUIState::Actuating()];

  FakeContainerHeaderConsumer* late_consumer =
      [[FakeContainerHeaderConsumer alloc] init];
  late_manager.consumer = late_consumer;

  EXPECT_EQ(late_consumer.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(late_consumer.headerConfigurations, initial_configurations_);
  EXPECT_EQ(late_consumer.updateCallCount, 1u);

  late_manager.consumer = late_consumer;
  EXPECT_EQ(late_consumer.updateCallCount, 1u);

  [late_manager disconnect];
}

// Tests that a nil actuation header source keeps the header hidden even while
// actuating and ignores item taps safely.
TEST_F(GeminiContainerHeaderManagerTest,
       NilActuationSourceHidesHeaderDuringActuation) {
  GeminiContainerHeaderManager* nil_source_manager =
      [[GeminiContainerHeaderManager alloc] initWithActuationHeaderSource:nil];
  FakeContainerHeaderConsumer* nil_source_consumer =
      [[FakeContainerHeaderConsumer alloc] init];
  nil_source_manager.consumer = nil_source_consumer;

  [nil_source_manager updateForUIState:GeminiContainerUIState::Actuating()];

  EXPECT_EQ(nil_source_consumer.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(nil_source_consumer.headerConfigurations, nil);
  EXPECT_EQ(nil_source_consumer.updateCallCount, 1u);

  [nil_source_manager didTriggerHeaderItemWithIdentifier:@"ignored_item"];
  [nil_source_manager disconnect];
}

// Tests that `disconnect` detaches the active source without mutating the
// consumer, and ignores subsequent state updates and item taps.
TEST_F(GeminiContainerHeaderManagerTest,
       DisconnectDetachesSourceAndPreventsFurtherUpdates) {
  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];
  const NSUInteger update_calls = consumer_.updateCallCount;

  [manager_ disconnect];

  EXPECT_EQ(actuation_source_.delegate, nil);
  EXPECT_EQ(consumer_.updateCallCount, update_calls);

  [manager_ updateForUIState:GeminiContainerUIState::Actuating()];
  [manager_ updateForUIState:GeminiContainerUIState::Minimized(
                                 /*has_grabber=*/NO)];
  [manager_ didTriggerHeaderItemWithIdentifier:@"after_disconnect"];
  EXPECT_EQ(actuation_source_.delegate, nil);
  EXPECT_EQ(consumer_.updateCallCount, update_calls);
  EXPECT_EQ(actuation_source_.triggeredIdentifiers.count, 0u);
}
