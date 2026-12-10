// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {recordEnumeration} from '../../metrics_utils.js';

/**
 * User actions inside the NTP Launchpad widget. This enum must match the
 * numbering for NtpLaunchpadUserAction in enums.xml. These values are
 * persisted to logs. Entries should not be renumbered, removed or reused.
 */
// LINT.IfChange(NtpLaunchpadUserAction)
export enum LaunchpadUserAction {
  TASK_URL_CLICKED = 0,
  AGENT_ACTUATION_TRIGGERED = 1,
  TASK_COMPLETED = 2,
  TASK_DISMISSED = 3,
  REFRESH_CLICKED = 4,
  SHOW_MORE_CLICKED = 5,
  MAX_VALUE = SHOW_MORE_CLICKED,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:NtpLaunchpadUserAction)

export function recordLaunchpadUserAction(action: LaunchpadUserAction) {
  recordEnumeration(
      'NewTabPage.Launchpad.UserAction', action,
      LaunchpadUserAction.MAX_VALUE + 1);
}
