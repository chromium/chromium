// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_POLICY_RESTRICTION_SCHEDULE_DEVICE_RESTRICTION_SCHEDULE_CONTROLLER_H_
#define CHROMEOS_ASH_COMPONENTS_POLICY_RESTRICTION_SCHEDULE_DEVICE_RESTRICTION_SCHEDULE_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/component_export.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "components/prefs/pref_change_registrar.h"

class PrefRegistrySimple;
class PrefService;

namespace base {
class Clock;
class ListValue;
}  // namespace base

namespace policy {

class WeeklyTimeIntervalChecked;

// This class observes the pref `kDeviceRestrictionSchedule`, and handles
// restricting the device access when the schedule is active.
class COMPONENT_EXPORT(CHROMEOS_ASH_COMPONENTS_POLICY)
    DeviceRestrictionScheduleController {
 public:
  class Observer : public base::CheckedObserver {
   public:
    ~Observer() override = default;

    // Called when the restriction schedule state changes. `enabled` is set to
    // true if restriction schedule is enabled, and false otherwise.
    virtual void OnRestrictionScheduleStateChanged(bool enabled) {}

    // Called when the restriction schedule message changes.
    virtual void OnRestrictionScheduleMessageChanged() {}
  };

  // `local_state` must not be null and must outlive `this`.
  explicit DeviceRestrictionScheduleController(PrefService* local_state);

  DeviceRestrictionScheduleController(
      const DeviceRestrictionScheduleController&) = delete;
  DeviceRestrictionScheduleController& operator=(
      const DeviceRestrictionScheduleController&) = delete;

  ~DeviceRestrictionScheduleController();

  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

  bool RestrictionScheduleEnabled() const;
  std::u16string RestrictionScheduleEndDay() const;
  std::u16string RestrictionScheduleEndTime() const;

  // Returns the start time of the next restriction schedule interval if a
  // schedule is set and not currently active, or `std::nullopt` otherwise.
  std::optional<base::Time> NextRestrictionScheduleStartTime() const;

  // `clock` must outlive `this` or remain valid until replaced by another call.
  void SetClockForTesting(const base::Clock& clock);

  // `timer` must not be null.
  void SetMessageUpdateTimerForTesting(
      std::unique_ptr<base::WallClockTimer> timer);

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  enum class State { kRegular, kRestricted };

  void OnPolicyUpdated();
  void Run();

  void RestrictionScheduleMessageChanged();

  std::optional<base::Time> GetNextRunTime(base::Time current_time) const;
  State GetCurrentState(base::Time current_time) const;
  bool UpdateIntervalsIfChanged(const base::ListValue& policy_value);

  void StartRunTimer(base::Time next_run_time);
  void StartMessageUpdateTimer(base::Time current_time);

  raw_ref<const base::Clock> clock_;
  PrefChangeRegistrar registrar_;

  std::vector<WeeklyTimeIntervalChecked> intervals_;
  State state_ = State::kRegular;
  std::optional<base::Time> next_run_time_;

  base::WallClockTimer run_timer_;
  std::unique_ptr<base::WallClockTimer> message_update_timer_;

  base::ObserverList<Observer> observers_;
};

}  // namespace policy

#endif  // CHROMEOS_ASH_COMPONENTS_POLICY_RESTRICTION_SCHEDULE_DEVICE_RESTRICTION_SCHEDULE_CONTROLLER_H_
