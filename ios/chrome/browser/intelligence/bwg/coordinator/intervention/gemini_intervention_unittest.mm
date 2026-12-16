// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention+subclassing.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Fake delegate recording mutation requests and change notifications.
@interface FakeGeminiInterventionDelegate
    : NSObject <GeminiInterventionDelegate>
// Number of append requests received.
@property(nonatomic, assign) int appendCount;
// Number of remove requests received.
@property(nonatomic, assign) int removeCount;
// Number of replace requests received.
@property(nonatomic, assign) int replaceCount;
// Number of change notifications received.
@property(nonatomic, assign) int changeCount;
// Most recently appended item.
@property(nonatomic, strong) ActuationWorklogItem* lastAppendedItem;
// Most recently removed entry.
@property(nonatomic, strong) ActuationWorklogEntry* lastRemovedEntry;
@end

@implementation FakeGeminiInterventionDelegate

- (ActuationWorklogEntry*)intervention:(GeminiIntervention*)intervention
                   appendEntryWithItem:(ActuationWorklogItem*)item {
  self.appendCount++;
  self.lastAppendedItem = item;
  return [[ActuationWorklogEntry alloc] initWithItem:item chip:nil];
}

- (void)intervention:(GeminiIntervention*)intervention
         removeEntry:(ActuationWorklogEntry*)entry {
  self.removeCount++;
  self.lastRemovedEntry = entry;
}

- (ActuationWorklogEntry*)intervention:(GeminiIntervention*)intervention
                          replaceEntry:(ActuationWorklogEntry*)entry
                              withItem:(ActuationWorklogItem*)item {
  self.replaceCount++;
  return [[ActuationWorklogEntry alloc] initWithItem:item chip:nil];
}

- (void)interventionDidChange:(GeminiIntervention*)intervention {
  self.changeCount++;
}

@end

// Subclass recording lifecycle hook calls and forwarding an optional removal
// during `willStop`.
@interface RecordingGeminiIntervention : GeminiIntervention
// Number of times `didStart` ran.
@property(nonatomic, assign) int didStartCount;
// Number of times `willStop` ran.
@property(nonatomic, assign) int willStopCount;
// Entry passed to `removeEntry:` during `willStop`, if set.
@property(nonatomic, strong) ActuationWorklogEntry* entryToRemoveOnStop;
@end

@implementation RecordingGeminiIntervention

- (ActuationInterventionData*)data {
  return [ActuationInterventionData inputItem];
}

- (void)didStart {
  self.didStartCount++;
}

- (void)willStop {
  self.willStopCount++;
  if (self.entryToRemoveOnStop) {
    [self removeEntry:self.entryToRemoveOnStop];
  }
}

@end

namespace {

using GeminiInterventionTest = PlatformTest;

// Tests that `startWithDelegate:` invokes `didStart` once.
TEST_F(GeminiInterventionTest, RunsDidStartOnce) {
  FakeGeminiInterventionDelegate* delegate =
      [[FakeGeminiInterventionDelegate alloc] init];
  RecordingGeminiIntervention* intervention =
      [[RecordingGeminiIntervention alloc] init];

  [intervention startWithDelegate:delegate];
  EXPECT_EQ(intervention.didStartCount, 1);
}

// Tests that `stop` skips `willStop` when never started, runs `willStop` once
// with the delegate still attached when started, and ignores repeated calls.
TEST_F(GeminiInterventionTest, StopSkipsWillStopBeforeStartAndRunsOnce) {
  RecordingGeminiIntervention* unstarted =
      [[RecordingGeminiIntervention alloc] init];
  [unstarted stop];
  [unstarted stop];
  EXPECT_EQ(unstarted.willStopCount, 0);

  FakeGeminiInterventionDelegate* delegate =
      [[FakeGeminiInterventionDelegate alloc] init];
  RecordingGeminiIntervention* started =
      [[RecordingGeminiIntervention alloc] init];
  [started startWithDelegate:delegate];
  ActuationWorklogEntry* entry = [started
      appendEntryWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Step"]];
  ASSERT_NE(entry, nil);
  started.entryToRemoveOnStop = entry;

  [started stop];
  EXPECT_EQ(started.willStopCount, 1);
  EXPECT_EQ(delegate.removeCount, 1);
  EXPECT_EQ(delegate.lastRemovedEntry, entry);

  [started stop];
  EXPECT_EQ(started.willStopCount, 1);
  EXPECT_EQ(delegate.removeCount, 1);
}

// Tests that subclassing helpers forward to the delegate while started and are
// no-ops before start and after `stop`.
TEST_F(GeminiInterventionTest, HelpersForwardWhileStartedAndNoOpAfterStop) {
  FakeGeminiInterventionDelegate* delegate =
      [[FakeGeminiInterventionDelegate alloc] init];
  RecordingGeminiIntervention* intervention =
      [[RecordingGeminiIntervention alloc] init];
  ActuationWorklogItem* item =
      [ActuationWorklogItem simpleItemWithTitle:@"Step"];
  ActuationWorklogItem* replacement =
      [ActuationWorklogItem simpleItemWithTitle:@"Updated"];
  ActuationWorklogEntry* dummy =
      [[ActuationWorklogEntry alloc] initWithItem:item chip:nil];

  EXPECT_EQ([intervention appendEntryWithItem:item], nil);
  [intervention appendHelpNeededMessage:@"Prompt"];
  [intervention removeEntry:dummy];
  EXPECT_EQ([intervention replaceEntry:dummy withItem:replacement], nil);
  [intervention notifyDidChange];
  EXPECT_EQ(delegate.appendCount, 0);
  EXPECT_EQ(delegate.removeCount, 0);
  EXPECT_EQ(delegate.replaceCount, 0);
  EXPECT_EQ(delegate.changeCount, 0);

  [intervention startWithDelegate:delegate];
  ActuationWorklogEntry* appended = [intervention appendEntryWithItem:item];
  ASSERT_NE(appended, nil);
  [intervention appendHelpNeededMessage:@"Prompt"];
  EXPECT_NSEQ(delegate.lastAppendedItem.subtitle, @"Prompt");
  ActuationWorklogEntry* replaced = [intervention replaceEntry:appended
                                                      withItem:replacement];
  ASSERT_NE(replaced, nil);
  [intervention removeEntry:replaced];
  [intervention notifyDidChange];
  EXPECT_EQ(delegate.appendCount, 2);
  EXPECT_EQ(delegate.removeCount, 1);
  EXPECT_EQ(delegate.replaceCount, 1);
  EXPECT_EQ(delegate.changeCount, 1);

  [intervention stop];
  EXPECT_EQ([intervention appendEntryWithItem:item], nil);
  [intervention appendHelpNeededMessage:@"Prompt"];
  [intervention removeEntry:replaced];
  EXPECT_EQ([intervention replaceEntry:replaced withItem:replacement], nil);
  [intervention notifyDidChange];
  EXPECT_EQ(delegate.appendCount, 2);
  EXPECT_EQ(delegate.removeCount, 1);
  EXPECT_EQ(delegate.replaceCount, 1);
  EXPECT_EQ(delegate.changeCount, 1);
}

}  // namespace
