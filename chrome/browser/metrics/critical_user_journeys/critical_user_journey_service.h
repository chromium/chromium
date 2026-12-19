// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_SERVICE_H_
#define CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_SERVICE_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_session.h"
#include "components/keyed_service/core/keyed_service.h"

class Profile;

namespace ui {
class TrackedElement;
}

namespace metrics {

class CriticalUserJourney;
class CriticalUserJourneyRegistry;

// Service responsible for tracking and managing active Critical User Journeys.
// Listens for journey start triggers and manages the lifecycle of journey
// sessions.
class CriticalUserJourneyService : public KeyedService {
 public:
  // LINT.IfChange(CriticalUserJourneyHaTSEvent)
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class CriticalUserJourneyHaTSEvent {
    // The request to show the survey was sent to the HaTS service.
    kTriggered = 0,
    // The survey was successfully displayed to the user.
    kShown = 1,
    // The survey request was rejected or failed to show (e.g. due to rate
    // limiting or cooldown).
    kFailed = 2,
    kMaxValue = kFailed,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:CriticalUserJourneyHaTSEvent)

  // Constructs the service with `registry` and subscribes to starting triggers
  // for all enabled journeys in it. `registry` must be non-null when
  // `kCriticalUserJourneyService` is enabled; when disabled, `registry` is
  // ignored and no triggers are subscribed.
  CriticalUserJourneyService(
      Profile* profile,
      std::unique_ptr<CriticalUserJourneyRegistry> registry);
  ~CriticalUserJourneyService() override;

  CriticalUserJourneyService(const CriticalUserJourneyService&) = delete;
  CriticalUserJourneyService& operator=(const CriticalUserJourneyService&) =
      delete;

  // Returns the registry owned by this service, or nullptr when
  // `kCriticalUserJourneyService` is disabled.
  const CriticalUserJourneyRegistry* registry_for_testing() const {
    return registry_.get();
  }

  // Callback returning a random double in [0.0, 1.0) to override
  // `base::RandDouble()` when testing exit-branch survey sampling.
  using RandDoubleCallback = base::RepeatingCallback<double()>;
  void SetRandDoubleCallbackForTesting(RandDoubleCallback callback) {
    rand_double_callback_ = std::move(callback);
  }

 private:
  // Helper function to subscribe the first step of a journey into
  // `subscriptions_` so it can be tracked.
  void RegisterJourneyTrigger(const CriticalUserJourney* journey,
                              const CriticalUserJourneyStep* step,
                              std::optional<int> metric_id);

  void OnJourneyStarted(const CriticalUserJourney* journey,
                        std::optional<int> metric_id,
                        ui::TrackedElement* element);
  // Invoked for every terminal `JourneyResult` (`kCompleted`, `kAbandoned`,
  // `kAbandonedBelowDwell`, `kAbandonedAboveDwell`, `kAborted`, and `kTimeout`)
  // so `session` is always removed from `active_sessions_`. Only `kCompleted`
  // and `kAbandoned` (an exit branch reached within `[min_dwell, max_dwell]`)
  // are eligible to launch a HaTS survey.
  void OnJourneyEnded(CriticalUserJourneySession* session,
                      CriticalUserJourneySession::JourneyResult result);

  void LogHaTSEventAndRunCallback(const std::string& journey_name,
                                  CriticalUserJourneyHaTSEvent event,
                                  base::RepeatingClosure callback);

  const raw_ptr<Profile> profile_;
  std::unique_ptr<CriticalUserJourneyRegistry> registry_;
  std::vector<std::unique_ptr<CriticalUserJourneySession>> active_sessions_;
  std::vector<base::CallbackListSubscription> subscriptions_;
  RandDoubleCallback rand_double_callback_;
};

}  // namespace metrics

#endif  // CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_SERVICE_H_
