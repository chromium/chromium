// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_IOS_CHROME_LIVE_ACTIVITY_MANAGER_H_
#define IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_IOS_CHROME_LIVE_ACTIVITY_MANAGER_H_

#import <Foundation/Foundation.h>

#import <string_view>

#import "base/observer_list.h"
#import "base/observer_list_types.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/live_activity/public/constants.h"

@class LiveActivityHandler;
@class LiveActivityObserverBridge;

// Feature-agnostic profile-scoped `KeyedService` that owns the Swift
// `@MainActor` `LiveActivityHandler` and dispatches lifecycle notifications to
// registered C++ `Observer`s.
class IOSChromeLiveActivityManager : public KeyedService {
 public:
  // Interface for observing profile-scoped `ActivityKit` Live Activity
  // lifecycle events. Each `activity_id` (the `ActivityKit` `Activity.id`
  // UUID) maps 1:1 to a single `Activity<T>` instance for one
  // `LiveActivityFeature`. `feature` routes events across features (including
  // start failures with no `activity_id`, initial starts before an observer
  // learns `activity_id`, cold-start/idle transitions, and post-clear
  // background completions), while `activity_id` disambiguates successive
  // instances for the same `feature`.
  class Observer : public base::CheckedObserver {
   public:
    // Called when a Live Activity for `feature` starts or updates with
    // `activity_id`.
    virtual void OnLiveActivityDidStart(LiveActivityFeature feature,
                                        std::string_view activity_id) {}

    // Called when starting a Live Activity for `feature` fails with the
    // localized or debug `error_description` from `ActivityKit`.
    virtual void OnLiveActivityDidFailToStart(
        LiveActivityFeature feature,
        std::string_view error_description) {}

    // Called when a Live Activity for `feature` identified by `activity_id`
    // transitions to `state`.
    virtual void OnLiveActivityDidChangeState(LiveActivityFeature feature,
                                              std::string_view activity_id,
                                              LiveActivityState state) {}

    // Called when a bounded background task window for a Live Activity for
    // `feature` identified by `activity_id` finishes with `outcome`.
    virtual void OnLiveActivityBackgroundDidFinish(
        LiveActivityFeature feature,
        std::string_view activity_id,
        LiveActivityOutcome outcome) {}
  };

  explicit IOSChromeLiveActivityManager(std::string_view profile_name);
  IOSChromeLiveActivityManager(const IOSChromeLiveActivityManager&) = delete;
  IOSChromeLiveActivityManager& operator=(const IOSChromeLiveActivityManager&) =
      delete;
  ~IOSChromeLiveActivityManager() override;

  // `KeyedService` implementation.
  void Shutdown() override;

  // Registers or unregisters a lifecycle `observer`.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Returns the profile-scoped Swift `LiveActivityHandler` vending
  // feature-specific Live Activity managers, or `nil` after `Shutdown()`.
  LiveActivityHandler* GetLiveActivityHandler() const;

  // Called by `LiveActivityObserverBridge` when a Live Activity for `feature`
  // starts or updates with `activity_id`.
  void OnActivityDidStart(LiveActivityFeature feature,
                          std::string_view activity_id);

  // Called by `LiveActivityObserverBridge` when a Live Activity for `feature`
  // fails to start with `error_description`.
  void OnActivityDidFailToStart(LiveActivityFeature feature,
                                std::string_view error_description);

  // Called by `LiveActivityObserverBridge` when a Live Activity for `feature`
  // identified by `activity_id` changes to `state`.
  void OnActivityDidChangeState(LiveActivityFeature feature,
                                std::string_view activity_id,
                                LiveActivityState state);

  // Called by `LiveActivityObserverBridge` when a bounded background task
  // window for a Live Activity for `feature` identified by `activity_id`
  // finishes with `outcome`.
  void OnActivityBackgroundDidFinish(LiveActivityFeature feature,
                                     std::string_view activity_id,
                                     LiveActivityOutcome outcome);

 private:
  // Registered lifecycle observers; observers must unregister before
  // destruction (e.g., via `base::ScopedObservation` reset in `Shutdown()`).
  base::ObserverList<Observer, /*check_empty=*/true> observers_;

  // Swift `@MainActor` Live Activity hub owned by this manager, shut down and
  // cleared in `Shutdown()`.
  LiveActivityHandler* handler_ = nil;

  // Objective-C observer bridge forwarding `LiveActivityHandler` lifecycle
  // callbacks to `observers_`, disconnected and cleared in `Shutdown()`.
  LiveActivityObserverBridge* observer_bridge_ = nil;
};

#endif  // IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_IOS_CHROME_LIVE_ACTIVITY_MANAGER_H_
