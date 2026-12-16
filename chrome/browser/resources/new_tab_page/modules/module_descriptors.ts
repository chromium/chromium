// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Registers all NTP modules given their respective descriptors.
 */

import {microsoftAuthModuleDescriptor} from './authentication/microsoft_auth_module.js';
import {googleCalendarDescriptor} from './calendar/google_calendar_module.js';
import {outlookCalendarDescriptor} from './calendar/outlook_calendar_module.js';
import {chromeShortcutsDescriptor} from './chrome_shortcuts/chrome_shortcuts_widget.js';
// <if expr="not is_official_build">
import {dummyV2Descriptor} from './dummy/module.js';
// </if>
import {driveModuleDescriptor} from './file_suggestion/drive_module.js';
import {microsoftFilesModuleDescriptor} from './file_suggestion/microsoft_files_module.js';
import {launchpadDescriptor} from './launchpad/launchpad_widget.js';
import type {ModuleDescriptor} from './module_descriptor.js';
import {mostRelevantTabResumptionDescriptor} from './most_relevant_tab_resumption/module.js';
import {tabGroupsDescriptor} from './tab_groups/module.js';
import {openWindowsDescriptor} from './widget_platform/widgets/open_windows/open_windows_widget.js';
import {recentlyClosedDescriptor} from './widget_platform/widgets/recently_closed/recently_closed_widget.js';

export const descriptors: ModuleDescriptor[] = [];
descriptors.push(mostRelevantTabResumptionDescriptor);
descriptors.push(driveModuleDescriptor);
descriptors.push(googleCalendarDescriptor);
descriptors.push(microsoftAuthModuleDescriptor);
descriptors.push(outlookCalendarDescriptor);
descriptors.push(microsoftFilesModuleDescriptor);
descriptors.push(tabGroupsDescriptor);
descriptors.push(launchpadDescriptor);
descriptors.push(recentlyClosedDescriptor);
descriptors.push(chromeShortcutsDescriptor);
descriptors.push(openWindowsDescriptor);

// <if expr="not is_official_build">
descriptors.push(dummyV2Descriptor);
// </if>
