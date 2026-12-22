// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_POLICY_REPORTING_METRICS_REPORTING_CLASS_TOOLS_CLASS_TOOLS_SESSION_EVENTS_OBSERVER_H_
#define CHROME_BROWSER_ASH_POLICY_REPORTING_METRICS_REPORTING_CLASS_TOOLS_CLASS_TOOLS_SESSION_EVENTS_OBSERVER_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "chromeos/ash/components/boca/boca_session_manager.h"
#include "chromeos/ash/components/metrics_reporting/metric_event_observer.h"
#include "components/reporting/proto/synced/metric_data.pb.h"

class Profile;

namespace boca {
class Session;
class UserIdentity;
}  // namespace boca

namespace reporting {

// Event observer that reports when a Class Tools session starts or ends on a
// student's device.
// Reporting is controlled by the `ReportClassToolsSessions` user policy.
// Not thread-safe: create, use and destroy it on the same sequence.
class ClassToolsSessionEventsObserver
    : public MetricEventObserver,
      public ::ash::boca::BocaSessionManager::Observer {
 public:
  // Gets the Boca session manager for the observer and notifies it before the
  // profile is destroyed or the user signs out.
  class Delegate {
   public:
    using BocaSessionManagerCallback =
        base::OnceCallback<void(::ash::boca::BocaSessionManager*)>;

    virtual ~Delegate() = default;

    // Runs `callback` with the Boca session manager when the user session
    // starts, or right away if it has started. Passes nullptr if Class Tools
    // isn't enabled for the user as a student.
    virtual void GetBocaSessionManagerWhenReady(
        BocaSessionManagerCallback callback) = 0;

    // Sets a callback that runs before the profile is destroyed. The profile's
    // `BocaManager` keyed service owns the Boca session manager.
    virtual void SetOnProfileWillBeDestroyedCallback(
        base::OnceClosure callback) = 0;

    // Sets a callback that runs when the user is about to sign out or Chrome is
    // about to exit.
    virtual void SetOnSignOutCallback(base::OnceClosure callback) = 0;
  };

  // Creates an observer for the given user profile. `profile` must not be
  // null. The observer keeps a pointer to it until the profile is about to be
  // destroyed.
  static std::unique_ptr<ClassToolsSessionEventsObserver> CreateForProfile(
      Profile* profile);

  // Creates an observer with a test delegate. `delegate` must not be null.
  static std::unique_ptr<ClassToolsSessionEventsObserver> CreateForTesting(
      std::unique_ptr<Delegate> delegate);

  ClassToolsSessionEventsObserver(const ClassToolsSessionEventsObserver&) =
      delete;
  ClassToolsSessionEventsObserver& operator=(
      const ClassToolsSessionEventsObserver&) = delete;
  ~ClassToolsSessionEventsObserver() override;

  // MetricEventObserver:
  void SetOnEventObservedCallback(MetricRepeatingCallback callback) override;
  void SetReportingEnabled(bool is_enabled) override;

  // ::ash::boca::BocaSessionManager::Observer:
  void OnSessionStarted(const std::string& session_id,
                        const ::boca::UserIdentity& producer) override;
  void OnSessionEnded(const std::string& session_id) override;

 private:
  explicit ClassToolsSessionEventsObserver(std::unique_ptr<Delegate> delegate);

  void OnBocaSessionManagerReady(
      ::ash::boca::BocaSessionManager* boca_session_manager);

  // Stops observing the Boca session manager for good and drops the pointer
  // to it.
  void StopObserving();

  // Reports an active session as ended, since the student is leaving it, then
  // stops observing.
  void OnSignOut();

  // Starts or stops observing the Boca session manager to match whether
  // reporting is enabled. When observing starts during an active session,
  // reports that session as started, since the Boca session manager doesn't
  // replay it.
  void UpdateObservation();

  // Reports `session` as started.
  void ReportSessionStarted(const ::boca::Session& session);
  // Reports `session` as ended, with why it ended.
  void ReportSessionEnded(const ::boca::Session& session,
                          ClassToolsSessionData::EndReason end_reason);
  void ReportSessionEvent(MetricEventType event_type,
                          const ::boca::Session& session,
                          ClassToolsSessionData::EndReason end_reason);

  SEQUENCE_CHECKER(sequence_checker_);

  const std::unique_ptr<Delegate> delegate_
      GUARDED_BY_CONTEXT(sequence_checker_);

  bool is_reporting_enabled_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool requested_boca_session_manager_ GUARDED_BY_CONTEXT(sequence_checker_) =
      false;
  // Set once the user signs out or the profile is about to be destroyed.
  bool is_stopped_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  raw_ptr<::ash::boca::BocaSessionManager> boca_session_manager_
      GUARDED_BY_CONTEXT(sequence_checker_) = nullptr;

  base::ScopedObservation<::ash::boca::BocaSessionManager,
                          ::ash::boca::BocaSessionManager::Observer>
      observation_ GUARDED_BY_CONTEXT(sequence_checker_){this};

  // Callback triggered when a session event is observed.
  MetricRepeatingCallback on_metric_observed_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<ClassToolsSessionEventsObserver> weak_ptr_factory_{this};
};

}  // namespace reporting

#endif  // CHROME_BROWSER_ASH_POLICY_REPORTING_METRICS_REPORTING_CLASS_TOOLS_CLASS_TOOLS_SESSION_EVENTS_OBSERVER_H_
