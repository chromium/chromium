// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/notifications/scheduler/public/schedule_params.h"

namespace notifications {

ScheduleParams::ScheduleParams() : priority(Priority::kLow) {}

ScheduleParams::ScheduleParams(const ScheduleParams& other) = default;

ScheduleParams::ScheduleParams(ScheduleParams&& other) = default;

ScheduleParams& ScheduleParams::operator=(const ScheduleParams& other) =
    default;

ScheduleParams& ScheduleParams::operator=(ScheduleParams&& other) = default;

ScheduleParams::~ScheduleParams() = default;

bool ScheduleParams::operator==(const ScheduleParams& other) const = default;

}  // namespace notifications
