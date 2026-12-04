// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/status_collector/child_activity_storage.h"

#include <algorithm>

#include "ash/constants/ash_pref_names.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/user_manager/user_manager.h"

namespace policy {

ChildActivityStorage::ChildActivityStorage(PrefService* pref_service,
                                           const std::string& pref_name,
                                           base::TimeDelta day_start_offset)
    : ActivityStorage(pref_service, pref_name, day_start_offset) {
  CHECK(user_manager::UserManager::Get()->IsLoggedInAsChildUser(),
        base::NotFatalUntil::M160);
}

ChildActivityStorage::~ChildActivityStorage() = default;

void ChildActivityStorage::AddActivityPeriod(base::Time start,
                                             base::Time end,
                                             base::Time now) {
  if (start > end) {
    LOG(ERROR) << "Activity period start " << start << " is after end " << end;
    return;
  }

  ScopedDictPrefUpdate update(pref_service_, pref_name_);
  base::DictValue& activity_times = update.Get();

  // Assign the period to day buckets in local time.
  // TODO(crbug.com/589755671): A day is 23 or 25 hours long when DST starts
  // or ends, so adding base::Days(1) can assign activity to the wrong day.
  base::Time day_start = GetBeginningOfDay(start);
  if (start < day_start)
    day_start -= base::Days(1);
  while (day_start < end) {
    day_start += base::Days(1);
    int64_t activity = (std::min(end, day_start) - start).InMilliseconds();
    const std::string key = MakeActivityPeriodPrefKey(
        LocalTimeToUtcDayStart(start), /*activity_id=*/"");
    int previous_activity = activity_times.FindInt(key).value_or(0);
    activity_times.Set(key, static_cast<int>(previous_activity + activity));

    StoreChildScreenTime(day_start - base::Days(1),
                         base::Milliseconds(activity), now);

    start = day_start;
  }
}

std::vector<enterprise_management::TimePeriod>
ChildActivityStorage::GetStoredActivityPeriods() {
  RemoveOverlappingActivityPeriods();
  return GetActivityPeriodsWithNoId();
}

void ChildActivityStorage::StoreChildScreenTime(base::Time activity_day_start,
                                                base::TimeDelta activity,
                                                base::Time now) {
  // Today's start time.
  base::Time today_start = GetBeginningOfDay(now);
  if (today_start > now)
    today_start -= base::Days(1);

  // This can happen on days when DST starts or ends. See the TODO in
  // AddActivityPeriod().
  if (activity_day_start > today_start) {
    LOG(ERROR) << "Activity day start " << activity_day_start
               << " is after today's start " << today_start;
  }

  base::TimeDelta previous_activity = base::Milliseconds(
      pref_service_->GetInteger(ash::prefs::kChildScreenTimeMilliseconds));

  // If this activity window belongs to the current day, the screen time pref
  // should be updated.
  if (activity_day_start == today_start) {
    pref_service_->SetInteger(ash::prefs::kChildScreenTimeMilliseconds,
                              (previous_activity + activity).InMilliseconds());
    pref_service_->SetTime(ash::prefs::kLastChildScreenTimeSaved, now);
    pref_service_->CommitPendingWrite();
  }
}

}  // namespace policy
