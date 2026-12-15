// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BASE_PERSISTENT_REPEATING_TIMER_H_
#define COMPONENTS_SIGNIN_PUBLIC_BASE_PERSISTENT_REPEATING_TIMER_H_

#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/timer/wall_clock_timer.h"

class PrefService;

namespace signin {

// This class fires a task repeatedly, across application restarts. The timer
// stores the date of the last invocation in a preference, which is persisted
// to disk.
//
// The task is due `delay` after the time at which it last actually ran (not
// the time at which it was due). Consequently:
// - If the preference was never set, the task runs as soon as `Start()` is
//   called.
// - If the timer is not running when the task is due (e.g. Chrome is not
//   running, or `Start()` was not called yet), the task runs when `Start()` is
//   next called, and the following runs are scheduled relative to that late
//   run. Missed runs are not caught up: the task runs only once, however many
//   periods were missed.
// - If the device is suspended while the timer is running and the task becomes
//   due, the task runs as soon as the device resumes.
//
// For example, with a 24-hour `delay`, `Start()` called at each Chrome
// startup, and Chrome started for the first time at noon on January 1st:
// - The task runs at noon on January 1st, as the preference was never set.
// - If Chrome is running at noon on January 2nd, the task runs then.
// - If Chrome is not running at noon on January 2nd and is started at 6pm on
//   January 2nd, the task runs at 6pm on January 2nd. It is then due at 6pm on
//   January 3rd, not at noon.
// - If Chrome is then closed before 6pm on January 3rd and started again at
//   noon on January 10th, the task runs once at noon on January 10th. It is
//   then due at noon on January 11th.
class PersistentRepeatingTimer {
 public:
  // The timer is not started at creation.
  // `prefs` must not be null.
  // `clock` and `tick_clock` may be null, in which case the default clocks will
  // be used. (They're injectable for testing purposes.)
  PersistentRepeatingTimer(PrefService* prefs,
                           const char* timer_last_update_pref_name,
                           base::TimeDelta delay,
                           base::RepeatingClosure task,
                           const base::Clock* clock = nullptr,
                           const base::TickClock* tick_clock = nullptr);

  ~PersistentRepeatingTimer();

  // Starts the timer. Calling Start() when the timer is running has no effect.
  // If the task is already due, it is run synchronously before returning.
  void Start();

 private:
  // Reads the date of the last event from the pref.
  base::Time GetLastFired();

  // Updates the pref with the current time.
  void SetLastFiredNow();

  // Called when |timer_| fires.
  void OnTimerFired();

  const raw_ref<PrefService> prefs_;
  const std::string last_fired_pref_name_;
  const base::TimeDelta delay_;
  base::RepeatingClosure user_task_;

  const raw_ref<const base::Clock> clock_;

  base::WallClockTimer wall_timer_;
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BASE_PERSISTENT_REPEATING_TIMER_H_
