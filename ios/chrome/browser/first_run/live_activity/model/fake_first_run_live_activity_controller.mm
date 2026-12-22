// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/fake_first_run_live_activity_controller.h"

@interface FakeFirstRunLiveActivityController ()

@property(nonatomic, readwrite, getter=isShutdownCalled) BOOL shutdownCalled;

@end

@implementation FakeFirstRunLiveActivityController

@synthesize delegate = _delegate;

#pragma mark - FirstRunLiveActivityController

- (NSInteger)rehydratedActiveStep {
  return self.rehydratedStep;
}

- (void)shutdown {
  self.shutdownCalled = YES;
}

@end
