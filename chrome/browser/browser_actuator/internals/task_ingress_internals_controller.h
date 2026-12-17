// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_TASK_INGRESS_INTERNALS_CONTROLLER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_TASK_INGRESS_INTERNALS_CONTROLLER_H_

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

#include "base/containers/circular_deque.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/types/expected.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals.mojom-forward.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/browser_actuator/public/browser_actuator_task_client.h"

class Profile;

namespace browser_actuator {

// Coordinates task ingress lifecycle and progress state for the
// chrome://browser-actuator-internals WebUI page.
class TaskIngressInternalsController
    : public BrowserActuatorTaskClient::Observer,
      public ProfileObserver {
 public:
  static constexpr size_t kMaxWorklogSteps = 200;

  using ClientFactory =
      base::RepeatingCallback<std::unique_ptr<BrowserActuatorTaskClient>()>;
  using StatusChangedCallback = base::RepeatingCallback<void(
      browser_actuator_internals::mojom::TaskIngressStatusSnapshotPtr)>;

  TaskIngressInternalsController(Profile* profile,
                                 StatusChangedCallback on_status_changed);
  TaskIngressInternalsController(ClientFactory client_factory,
                                 StatusChangedCallback on_status_changed);
  TaskIngressInternalsController(const TaskIngressInternalsController&) =
      delete;
  TaskIngressInternalsController& operator=(
      const TaskIngressInternalsController&) = delete;
  ~TaskIngressInternalsController() override;

  // Returns whether task ingress can currently create a task client.
  bool IsAvailable() const;

  // Returns the latest task ingress status snapshot.
  browser_actuator_internals::mojom::TaskIngressStatusSnapshotPtr GetSnapshot()
      const;

  // Validates `request` and starts a new task if idle/completed. Returns an
  // error description on validation failure, active task conflict, or
  // unavailable service.
  base::expected<void, std::string> StartTask(
      browser_actuator_internals::mojom::StartTaskIngressRequestPtr request);

  // Requests cancellation of the active task, if any.
  void CancelTask();

 private:
  enum class RunState {
    kIdle,
    kStarting,
    kRunning,
    kSucceeded,
    kFailed,
    kCancelled,
  };

  // BrowserActuatorTaskClient::Observer:
  void OnTaskStarted() override;
  void OnWorklogUpdate(std::string_view step_description) override;
  void OnTaskCompleted(
      const BrowserActuatorTaskClient::Result& result) override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  bool IsActiveState() const;
  browser_actuator_internals::mojom::TaskIngressRunStatePtr BuildRunState()
      const;
  std::unique_ptr<BrowserActuatorTaskClient> CreateClient() const;
  void NotifyStatusChanged() const;

  SEQUENCE_CHECKER(sequence_checker_);

  // Observed to detach any active task client before KeyedServices shut down.
  raw_ptr<Profile> profile_ GUARDED_BY_CONTEXT(sequence_checker_) = nullptr;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_
      GUARDED_BY_CONTEXT(sequence_checker_){this};

  ClientFactory client_factory_ GUARDED_BY_CONTEXT(sequence_checker_);
  StatusChangedCallback on_status_changed_
      GUARDED_BY_CONTEXT(sequence_checker_);

  RunState state_ GUARDED_BY_CONTEXT(sequence_checker_) = RunState::kIdle;
  base::circular_deque<std::string> worklog_steps_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::string error_message_ GUARDED_BY_CONTEXT(sequence_checker_);

  std::unique_ptr<BrowserActuatorTaskClient> active_client_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_TASK_INGRESS_INTERNALS_CONTROLLER_H_
