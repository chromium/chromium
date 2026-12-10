// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_DEADLINE_FORMATTER_H_
#define CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_DEADLINE_FORMATTER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/launchpad/launchpad_task.h"

namespace launchpad {

// Formats an unexpired `deadline` into a localized display label (e.g.,
// "Due today", "Due in 2 hours", "Due at 5:00 PM"), or an empty string if
// invalid or expired as of `now`.
std::string FormatTaskDeadline(const TaskDeadline& deadline,
                               base::Time now = base::Time::Now());

// Returns the next `base::Time` on or before which
// `FormatTaskDeadline(deadline, ...)` changes after `now` (waking at each
// local midnight for multi-day deadlines), or `std::nullopt` if no further
// label change occurs before expiration or if already expired/invalid.
std::optional<base::Time> GetNextDeadlineLabelUpdateTime(
    const TaskDeadline& deadline,
    base::Time now = base::Time::Now());

// Populates `deadline_label` on active `tasks` with valid, unexpired deadlines
// and clears it on all other tasks.
void PopulateDeadlineLabels(std::vector<LaunchpadTask>& tasks,
                            base::Time now = base::Time::Now());

}  // namespace launchpad

#endif  // CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_DEADLINE_FORMATTER_H_
