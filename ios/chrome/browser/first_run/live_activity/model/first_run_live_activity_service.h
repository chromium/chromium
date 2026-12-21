// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_SERVICE_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_SERVICE_H_

#import "base/memory/raw_ptr.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"

class LiveActivityService;

// `KeyedService` coordinating the First Run Experience (FRE) Onboarding Live
// Activity on top of `LiveActivityService`.
class FirstRunLiveActivityService : public KeyedService {
 public:
  explicit FirstRunLiveActivityService(
      LiveActivityService* live_activity_service);
  FirstRunLiveActivityService(const FirstRunLiveActivityService&) = delete;
  FirstRunLiveActivityService& operator=(const FirstRunLiveActivityService&) =
      delete;
  ~FirstRunLiveActivityService() override;

  // `KeyedService` implementation.
  void Shutdown() override;

  // Returns the rehydrated step from an active or unexpired First Run
  // Experience Live Activity, or `FirstRunLiveActivityStep::kNone` if none
  // exists.
  virtual FirstRunLiveActivityStep GetRehydratedStep();

 private:
  // Non-owning pointer to `LiveActivityService`, owned by
  // `IOSChromeLiveActivityManagerFactory`. Guaranteed non-null until cleared in
  // `Shutdown()`.
  raw_ptr<LiveActivityService> live_activity_service_ = nullptr;
};

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_SERVICE_H_
