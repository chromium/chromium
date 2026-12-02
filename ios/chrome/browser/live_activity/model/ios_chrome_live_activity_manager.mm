// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager.h"

#import "base/check.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/live_activity/model/live_activity_observer_bridge.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/features.h"

IOSChromeLiveActivityManager::IOSChromeLiveActivityManager(
    std::string_view profile_name)
    : handler_([[LiveActivityHandler alloc]
          initWithProfileName:base::SysUTF8ToNSString(profile_name)]),
      observer_bridge_(
          [[LiveActivityObserverBridge alloc] initWithManager:this]) {
  CHECK(IsIOSLiveActivityManagerEnabled());
  handler_.observer = observer_bridge_;
}

IOSChromeLiveActivityManager::~IOSChromeLiveActivityManager() {
  CHECK(!handler_);
  CHECK(!observer_bridge_);
}

void IOSChromeLiveActivityManager::Shutdown() {
  handler_.observer = nil;
  [observer_bridge_ disconnect];
  observer_bridge_ = nil;
  [handler_ shutdown];
  handler_ = nil;
}

void IOSChromeLiveActivityManager::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void IOSChromeLiveActivityManager::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

LiveActivityHandler* IOSChromeLiveActivityManager::GetLiveActivityHandler()
    const {
  return handler_;
}

void IOSChromeLiveActivityManager::OnActivityDidStart(
    LiveActivityFeature feature,
    std::string_view activity_id) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityDidStart(feature, activity_id);
  }
}

void IOSChromeLiveActivityManager::OnActivityDidFailToStart(
    LiveActivityFeature feature,
    std::string_view error_description) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityDidFailToStart(feature, error_description);
  }
}

void IOSChromeLiveActivityManager::OnActivityDidChangeState(
    LiveActivityFeature feature,
    std::string_view activity_id,
    LiveActivityState state) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityDidChangeState(feature, activity_id, state);
  }
}

void IOSChromeLiveActivityManager::OnActivityBackgroundDidFinish(
    LiveActivityFeature feature,
    std::string_view activity_id,
    LiveActivityOutcome outcome) {
  for (Observer& observer : observers_) {
    observer.OnLiveActivityBackgroundDidFinish(feature, activity_id, outcome);
  }
}
