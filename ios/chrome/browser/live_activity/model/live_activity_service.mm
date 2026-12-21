// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/live_activity_service.h"

#import "base/check.h"
#import "ios/chrome/browser/live_activity/model/live_activity_observer_bridge.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/features.h"

LiveActivityService::LiveActivityService(id<LiveActivityHandling> handler)
    : handler_(handler),
      observer_bridge_(
          [[LiveActivityObserverBridge alloc] initWithService:this]) {
  CHECK(IsIOSLiveActivityManagerEnabled());
  CHECK(handler_);
  handler_.observer = observer_bridge_;
}

LiveActivityService::~LiveActivityService() {
  CHECK(!handler_);
  CHECK(!observer_bridge_);
}

void LiveActivityService::Shutdown() {
  handler_.observer = nil;
  [observer_bridge_ disconnect];
  observer_bridge_ = nil;
  [handler_ shutdown];
  handler_ = nil;
}

void LiveActivityService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void LiveActivityService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

id<LiveActivityHandling> LiveActivityService::GetLiveActivityHandler() const {
  return handler_;
}

void LiveActivityService::OnActivityDidStart(LiveActivityFeature feature,
                                             std::string_view activity_id) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityDidStart(feature, activity_id);
  }
}

void LiveActivityService::OnActivityDidFailToStart(
    LiveActivityFeature feature,
    std::string_view error_description) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityDidFailToStart(feature, error_description);
  }
}

void LiveActivityService::OnActivityDidChangeState(LiveActivityFeature feature,
                                                   std::string_view activity_id,
                                                   LiveActivityState state) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityDidChangeState(feature, activity_id, state);
  }
}

void LiveActivityService::OnActivityBackgroundDidFinish(
    LiveActivityFeature feature,
    std::string_view activity_id,
    LiveActivityOutcome outcome) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityBackgroundDidFinish(feature, activity_id, outcome);
  }
}
