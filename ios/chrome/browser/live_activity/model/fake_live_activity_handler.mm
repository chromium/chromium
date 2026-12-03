// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/fake_live_activity_handler.h"

#import <memory>

#import "base/functional/bind.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager.h"
#import "ios/chrome/browser/live_activity/public/features.h"

class ProfileIOS;

@interface FakeLiveActivityHandler ()
@property(nonatomic, assign, readwrite, getter=isShutdownCalled)
    BOOL shutdownCalled;
@end

@implementation FakeLiveActivityHandler {
  // Weakly held observer matching `LiveActivityHandler` ownership semantics.
  __weak id<LiveActivityObserver> _observer;
}

- (instancetype)init {
  return [self initWithProfileName:@"TestProfile"];
}

- (instancetype)initWithProfileName:(NSString*)profileName {
  self = [super init];
  if (self) {
    _profileName = [profileName copy];
  }
  return self;
}

#pragma mark - LiveActivityHandling

- (id<LiveActivityObserver>)observer {
  return _observer;
}

- (void)setObserver:(id<LiveActivityObserver>)observer {
  _observer = observer;
}

- (void)shutdown {
  self.shutdownCalled = YES;
  self.observer = nil;
  self.firstRunManager = nil;
}

#pragma mark - LiveActivityObserver

- (void)activityDidStartWithFeature:(LiveActivityFeatureObjC)feature
                         activityID:(NSString*)activityID {
  [self.observer activityDidStartWithFeature:feature activityID:activityID];
}

- (void)activityDidFailToStartWithFeature:(LiveActivityFeatureObjC)feature
                         errorDescription:(NSString*)errorDescription {
  [self.observer activityDidFailToStartWithFeature:feature
                                  errorDescription:errorDescription];
}

- (void)activityDidChangeStateWithFeature:(LiveActivityFeatureObjC)feature
                               activityID:(NSString*)activityID
                                    state:(LiveActivityStateObjC)state {
  [self.observer activityDidChangeStateWithFeature:feature
                                        activityID:activityID
                                             state:state];
}

- (void)activityBackgroundDidFinishWithFeature:(LiveActivityFeatureObjC)feature
                                    activityID:(NSString*)activityID
                                       outcome:
                                           (LiveActivityOutcomeObjC)outcome {
  [self.observer activityBackgroundDidFinishWithFeature:feature
                                             activityID:activityID
                                                outcome:outcome];
}

@end

IOSChromeLiveActivityManagerFactory::TestingFactory
CreateFakeLiveActivityManagerFactory(id<LiveActivityHandling> handler) {
  return base::BindOnce(
      [](id<LiveActivityHandling> handler,
         ProfileIOS& /*profile*/) -> std::unique_ptr<KeyedService> {
        if (!IsIOSLiveActivityManagerEnabled()) {
          return nullptr;
        }
        return std::make_unique<IOSChromeLiveActivityManager>(handler);
      },
      handler);
}
